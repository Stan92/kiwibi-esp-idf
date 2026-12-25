"""Relie un programme Python à Kiwibi.

Le même protocole que le composant ESP-IDF, décrit dans le README du dépôt : MQTT chiffré
(TLS), et chaque message chiffré une seconde fois avec le secret de la carte (AES-256-GCM).

    pip install paho-mqtt cryptography

    device = kiwibi.Device(code, version="1.0.0")
    device.describe("desk_lamp", "Lampe de bureau")
    device.on_order("glow_level", set_level, name="Intensité",
                    parameters=[kiwibi.number("value", 1, 100, "%")])
    device.start()
    device.measure({"temperature": 21.4})
"""

import base64
import hashlib
import json
import os
import socket
import sys
import ssl
import threading
import time
import urllib.parse
from datetime import datetime, timezone

import paho.mqtt.client as mqtt
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

KEY_LENGTH = 64        # la clé de la carte : le mot de passe MQTT, puis le secret
RESEND_SECONDS = 60    # sans accusé après ce délai, la mesure est renvoyée
MAX_WAITING = 60       # envois gardés en mémoire pendant une coupure
MAX_CONTRACT_BYTES = 16 * 1024
SDK_VERSION = "0.10.0"   # celle du dépôt, envoyée à Kiwibi avec celle du programme
MAX_ELEMENTS = 64
MAX_ELEMENTS_BYTES = 16 * 1024
ELEMENTS_EVERY = 1.0   # la liste des éléments part au plus une fois par seconde

# À rendre par la fonction d'un ordre d'élément : l'ordre est en route, la carte répondra plus tard (reply).
LATER = object()


# --- Le vocabulaire de Kiwibi : kiwibi.Category.WATCH plutôt que "watch" ---
# Ce ne sont que des textes : un code ajouté à Kiwibi après cette version s'emploie en toutes lettres.

class Key:
    """Les clés des textes à traduire (translate). Kiwibi laisse de côté une clé qui ne désigne aucun texte.
    The keys of the texts to translate. Kiwibi ignores a key that names no text."""
    NAME = "name"   # le nom du modèle / the model's name
    signal = staticmethod(lambda code: "signal:" + code)            # mesure ou événement / measure or event
    about = staticmethod(lambda code: "about:signal:" + code)
    order = staticmethod(lambda code: "order:" + code)              # « light.on » pour un élément / for an element
    order_about = staticmethod(lambda code: "about:order:" + code)
    warning = staticmethod(lambda order: "warning:" + order)
    parameter = staticmethod(lambda order, parameter: "parameter:%s:%s" % (order, parameter))
    choice = staticmethod(lambda order, parameter, choice: "choice:%s:%s:%s" % (order, parameter, choice))
    group = staticmethod(lambda name: "group:" + name)
    kind = staticmethod(lambda kind: "kind:" + kind)


class Category:
    """Le rôle principal de la carte, pour son icône (describe(..., category=)). Une seule par carte."""
    SENSOR = "sensor"       # capteur : température, humidité, air…
    MOTION = "motion"       # détecteur de présence
    CONTACT = "contact"     # ouverture d'une porte, d'une fenêtre
    CAMERA = "camera"
    LIGHT = "light"         # lampe, ampoule
    PLUG = "plug"           # prise commandée
    SWITCH = "switch"       # interrupteur, relais
    CLIMATE = "climate"     # chauffage, climatisation, ventilation
    METER = "meter"         # compteur d'électricité, d'eau
    DISPLAY = "display"     # écran
    WATCH = "watch"         # montre, horloge
    RADIO = "radio"
    SPEAKER = "speaker"     # enceinte, sonnette
    GATEWAY = "gateway"     # passerelle vers d'autres objets
    OTHER = "other"


class Measure:
    """Mesures du vocabulaire commun : Kiwibi en connaît le nom et l'unité, rien à décrire."""
    TEMPERATURE = "temperature"            # °C
    HUMIDITY = "humidity"                  # %
    PRESSURE = "pressure"                  # hPa
    LIGHT = "light"                        # lux
    SOUND = "sound"                        # dB
    GAS_LEVEL = "gas_level"                # %, valeur brute
    GAS_RESISTANCE = "gas_resistance"      # Ω
    CHIP_TEMPERATURE = "chip_temperature"  # °C
    STORAGE_FREE = "storage_free"          # % de la carte mémoire
    BATTERY = "battery"                    # %, de 0 à 100
    BATTERY_VOLTAGE = "battery_voltage"    # V


class Event:
    """Événements du vocabulaire commun."""
    MOTION = "motion"
    PERSON = "person"
    SNAPSHOT = "snapshot"
    MOVED = "moved"
    WINDOW_OPEN = "window_open"
    AIR_POOR = "air_poor"
    GAS_ALARM = "gas_alarm"


CATEGORIES = {value for key, value in vars(Category).items() if key.isupper()}


class Refused(Exception):
    """À lever dans la fonction d'un ordre : la raison est montrée à l'utilisateur."""


# --- Les paramètres d'un ordre : ce que Kiwibi demandera à l'utilisateur ---

def _parameter(kind, code, name=None, required=True, **more):
    described = {"code": code, "kind": kind, "name": name, "required": None if required else False, **more}
    return {key: value for key, value in described.items() if value is not None}


def text(code, max_length=None, **more):
    return _parameter("text", code, max=max_length, **more)


def color(code, **more):
    """Six chiffres hexadécimaux en minuscules, sans « # » : « ff8800 ». La luminosité règle l'intensité."""
    return _parameter("color", code, **more)


def number(code, minimum, maximum, unit=None, **more):
    return _parameter("number", code, min=minimum, max=maximum, unit=unit, **more)


def switch(code, **more):
    """« on » ou « off »."""
    return _parameter("switch", code, **more)


def choose(code, choices, **more):
    """choices : {"warm": "Chaude", "cold": "Froide"}, 20 au plus."""
    return _parameter("choice", code, choices=[{"code": c, "name": n} for c, n in choices.items()], **more)


def choose_from(code, setting, **more):
    """Les choix sont ceux que la carte annonce dans un réglage (set_state), un par ligne."""
    return _parameter("text", code, **{"from": setting}, **more)


def time_of_day(code, **more):
    """« 07:30 »."""
    return _parameter("time", code, **more)


def days(code, **more):
    """« 12345 » : du lundi (1) au vendredi (5)."""
    return _parameter("days", code, **more)


class Device:
    def __init__(self, connection_code, version="1.0.0"):
        """connection_code : le texte donné par Kiwibi à la création de l'appareil. IL CONTIENT UNE
        CLÉ : ne l'écrivez ni dans un journal, ni dans un dépôt."""
        url = urllib.parse.urlsplit(connection_code.strip())
        key = url.password or ""
        if url.scheme != "mqtts" or not url.username or len(key) != KEY_LENGTH or not url.hostname or not url.port:
            raise ValueError("code de connexion incorrect ou incomplet")
        self._host, self._port, self._id = url.hostname, url.port, url.username
        self._password = key[:KEY_LENGTH // 2]
        # Le secret n'est jamais envoyé : son empreinte est la clé de chiffrement.
        self._cipher = AESGCM(hashlib.sha256(key[KEY_LENGTH // 2:].encode()).digest())
        self._certificate = url.fragment
        self._prefix = f"{url.path.strip('/')}/v1/{self._id}/"
        self._version = version

        self._lock = threading.Lock()
        self._handlers = {}      # ordre -> (fonction, description ou None)
        self._contract = None
        self._texts = {}
        self._measures, self._events = [], []
        self._state = {}
        self._waiting = {}       # id -> [adresse, contenu, heure d'envoi]
        self._executed = {}      # id de l'ordre -> réponse déjà donnée ; None : elle viendra (LATER)
        self._kinds = {}         # sorte d'élément -> sa description, ordres compris
        self._element_handlers = {}   # « light.brightness » -> fonction
        self._elements = None    # la dernière liste donnée, écrite
        self._elements_sent = None
        self._elements_at = 0.0
        self._elements_timer = None
        self._client = None
        self.connected = False
        # Pourquoi la dernière connexion a échoué, jusqu'à la liaison réussie suivante (en mémoire seulement).
        self.last_error = None

    # --- Avant start : ce que la carte sait faire ---

    def describe(self, model, name, maker=None, category=None, language=None):
        """Le modèle de la carte. C'est cet appel qui fait publier le contrat.
        category : son rôle principal, pour l'icône (Category.WATCH) ; sans, Kiwibi le devine."""
        if category and category not in CATEGORIES:
            print("kiwibi : catégorie « %s » inconnue de cette version, Kiwibi l'ignorera s'il ne la connaît pas non plus" % category)
        self._contract = {"contract": 1, "model": model, "name": name, "maker": maker, "category": category, "language": language}

    def translate(self, language, texts):
        """Les textes de la carte dans une autre langue (« en ») : {Key.signal("glow"): "Glow", ...}.
        language de describe : celle des textes eux-mêmes, le français par défaut.
        The board's texts in another language; describe's language is that of the texts themselves (French by default)."""
        self._texts.setdefault(language, {}).update(texts)

    def describe_measure(self, code, name, unit=None, decimals=1, about=None, confidential=False):
        """about : une phrase de 120 caractères au plus, sans adresse web ni balise.
        confidential : les valeurs ne vont à aucun service d'IA, sauf si un administrateur l'accepte."""
        self._measures.append({"code": code, "name": name, "unit": unit, "decimals": decimals, "about": about,
                               "confidential": confidential or None})

    def describe_event(self, code, name, alert=False, about=None, confidential=False):
        self._events.append({"code": code, "name": name, "alert": alert or None, "about": about,
                             "confidential": confidential or None})

    def on_order(self, code, handler, name=None, parameters=(), group=None, warning=None, lifetime=None, resend=False,
                 about=None):
        """handler(data) reçoit un dictionnaire de textes. Elle s'exécute dans la tâche MQTT : elle doit rendre
        la main vite. Sans « name », l'ordre doit exister dans le vocabulaire commun de Kiwibi."""
        described = name and {"code": code, "name": name, "group": group, "warning": warning, "lifetime": lifetime,
                              "resend": resend or None, "about": about, "parameters": list(parameters)}
        self._handlers[code] = (handler, described)

    def describe_element_kind(self, kind, name, group=None):
        """Une sorte d'objet derrière la carte : « light », « Ampoule ». Après describe."""
        self._kinds[kind] = {"kind": kind, "name": name, "group": group, "orders": []}

    def on_element_order(self, kind, code, handler, name, parameters=(), warning=None, lifetime=None, about=None):
        """handler(order, element, data) : l'identifiant de l'ordre, celui de l'objet visé, les paramètres.
        Rend LATER si la réponse viendra plus tard, par reply(order, ...). Sur la radio, une ampoule peut
        mettre plus d'une minute : donnez une validité qui le permet (lifetime=90)."""
        self._kinds[kind]["orders"].append({"code": code, "name": name, "warning": warning, "lifetime": lifetime,
                                            "about": about, "parameters": list(parameters)})
        self._element_handlers[f"{kind}.{code}"] = handler

    # --- La liaison ---

    def start(self):
        """Se connecte, puis se reconnecte seule après chaque coupure."""
        client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=self._id)
        client.username_pw_set(self._id, self._password)
        context = ssl.create_default_context()
        if self._certificate:
            # Cette autorité n'a signé qu'un certificat, celui de ce serveur : le reconnaître suffit.
            pem = "-----BEGIN CERTIFICATE-----\n" + self._certificate + "\n-----END CERTIFICATE-----\n"
            context.load_verify_locations(cadata=pem)
            context.check_hostname = False
        client.tls_set_context(context)
        # Publié par le serveur lui-même si le programme disparaît sans prévenir.
        client.will_set(self._prefix + "status", self._close("status", {"online": False}), qos=1, retain=True)
        client.on_connect, client.on_disconnect, client.on_message = self._on_connect, self._on_disconnect, self._on_message
        client.on_connect_fail = self._on_connect_fail
        self._client = client
        client.connect_async(self._host, self._port, keepalive=30)
        client.loop_start()

    def stop(self):
        """Kiwibi voit la carte partir, au lieu de constater son silence."""
        if self._client is None:
            return
        if self.connected:
            self._client.publish(self._prefix + "status", self._close("status", {"online": False}), qos=1, retain=True).wait_for_publish(5)
        self._client.disconnect()
        self._client.loop_stop()
        self._client, self.connected = None, False

    # --- Ce que la carte envoie ---

    def measure(self, values):
        """{"temperature": 21.4}. Hors ligne, les derniers envois attendent en mémoire."""
        self._keep("telemetry", {"values": values})

    def report(self, event, data=None):
        """Un événement : « motion ». data : des textes."""
        self._keep("events", {"type": event, "data": data or {}})

    def set_state(self, values):
        """L'état des réglages, montré dans Kiwibi : {"glow_level": "40"}. Des textes."""
        with self._lock:
            before = dict(self._state)
            self._state.update(values)
            changed = self._state != before
        if changed:
            self._publish_status()

    def set_elements(self, elements):
        """La liste complète des objets : [{"id": "a4c1…", "kind": "light", "name": "Salon", "reachable": True,
        "state": {"on": "on", "brightness": "80"}}]. Un objet absent a été retiré. Rien ne part si elle n'a
        pas changé, et au plus une fois par seconde. Appelable avant start : elle part à la connexion."""
        ids = [element["id"] for element in elements]
        written = json.dumps(elements, ensure_ascii=False, separators=(",", ":"))
        if len(elements) > MAX_ELEMENTS or len(set(ids)) != len(ids) or len(written.encode()) > MAX_ELEMENTS_BYTES:
            raise ValueError("liste refusée : 64 éléments et 16 Ko au plus, identifiants uniques")
        with self._lock:
            if written == self._elements:
                return
            self._elements = written
        self._publish_elements()

    def reply(self, order, error=None):
        """La réponse à un ordre dont la fonction a rendu LATER. error : la raison d'un échec."""
        answer = {"status": "failed", "error": error} if error else {"status": "done"}
        with self._lock:
            if self._executed.get(order) is not None:
                return   # déjà répondu
            self._executed[order] = answer
        self._publish("replies/" + order, answer)

    # --- Le reste est interne ---

    def _close(self, kind, message):
        """Chiffre. L'adresse MQTT est contrôlée aussi : un message recopié ailleurs est refusé."""
        nonce = os.urandom(12)
        content = message if isinstance(message, bytes) else json.dumps(message, ensure_ascii=False).encode()
        return b"\x01" + nonce + self._cipher.encrypt(nonce, content, (self._prefix + kind).encode())

    def _open(self, topic, closed):
        if len(closed) < 29 or closed[0] != 1:
            return None
        try:
            return json.loads(self._cipher.decrypt(closed[1:13], closed[13:], topic.encode()))
        except Exception:   # pas chiffré avec la clé de cette carte, ou illisible
            return None

    def _publish(self, kind, message, retain=False):
        if self.connected:
            self._client.publish(self._prefix + kind, self._close(kind, message), qos=1, retain=retain)

    def _publish_status(self, last_error=None):
        with self._lock:
            state = dict(self._state)
        status = {"online": True, "version": self._version, "sdk": SDK_VERSION, "capabilities": list(self._handlers), "state": state}
        if self._contract:
            status["contract"] = 1
        if last_error:
            status["health"] = {"last_error": last_error}   # seulement dans le premier état d'une liaison
        self._publish("status", status, retain=True)

    def _publish_contract(self):
        if not self._contract:
            return
        clean = lambda item: {key: value for key, value in item.items() if value is not None}
        contract = clean(self._contract)
        contract["measures"] = [clean(m) for m in self._measures]
        contract["events"] = [clean(e) for e in self._events]
        contract["orders"] = [clean(described) if described else code for code, (_, described) in self._handlers.items()]
        if self._kinds:
            contract["elements"] = [{**clean(kind), "orders": [clean(o) for o in kind["orders"]]} for kind in self._kinds.values()]
        if self._texts:
            contract["texts"] = self._texts
        size = len(json.dumps(contract).encode())
        if size > MAX_CONTRACT_BYTES:   # il serait refusé en entier
            print("kiwibi : contrat de %d octets, Kiwibi le refusera (16 Ko au plus)" % size)
            return
        self._publish("contract", contract, retain=True)

    def _publish_elements(self):
        """Gardée par le serveur MQTT. Si la précédente vient de partir, celle-ci attend la fin de la seconde."""
        if not self.connected:
            return
        with self._lock:
            if self._elements is None or self._elements == self._elements_sent:
                return
            wait = self._elements_at + ELEMENTS_EVERY - time.time()
            if wait > 0:
                if self._elements_timer is None or not self._elements_timer.is_alive():
                    self._elements_timer = threading.Timer(wait, self._publish_elements)
                    self._elements_timer.daemon = True
                    self._elements_timer.start()
                return
            written, self._elements_sent, self._elements_at = self._elements, self._elements, time.time()
        self._publish("elements", written.encode(), retain=True)

    def _keep(self, kind, message):
        identifier = os.urandom(16).hex()
        message = {"id": identifier, **message}
        if time.time() > 1_700_000_000:   # une horloge réglée ; sinon Kiwibi prend l'heure de réception
            message["at"] = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        with self._lock:
            if len(self._waiting) >= MAX_WAITING:
                del self._waiting[next(iter(self._waiting))]   # le plus ancien est perdu
            self._waiting[identifier] = [kind, message, 0.0]
        self._send_waiting()

    def _send_waiting(self, everything=False):
        """Un envoi reçu deux fois ne compte qu'une fois : il garde son identifiant."""
        if not self.connected:
            return
        now = time.time()
        with self._lock:
            due = [entry for entry in self._waiting.values() if everything or now - entry[2] > RESEND_SECONDS]
            for entry in due:
                entry[2] = now
        for kind, message, _ in due:
            self._publish(kind, message)

    def _note_error(self, code):
        last = self.last_error
        count = last["count"] + 1 if last and last["code"] == code else 1
        self.last_error = {"code": code, "count": count, "at": int(time.time())}

    def _on_connect_fail(self, client, userdata):
        # Appelée par paho pendant qu'il traite l'erreur : elle est encore lisible.
        error = sys.exc_info()[1]
        if isinstance(error, socket.gaierror):
            self._note_error("dns")
        elif isinstance(error, ssl.SSLError):
            self._note_error("tls")
        else:
            self._note_error("mqtt_unreachable")

    def _on_connect(self, client, userdata, flags, reason, properties):
        if reason.is_failure:
            self._note_error("mqtt_refused")   # Kiwibi refuse la clé
            return
        self.connected = True
        last_error, self.last_error = self.last_error, None
        client.subscribe([(self._prefix + "acks/+", 1), (self._prefix + "commands/+", 1)])
        self._publish_contract()   # avant l'état : Kiwibi sait ainsi nommer ce que l'état annonce
        self._publish_status(last_error)
        with self._lock:
            self._elements_sent = None   # la liste repart à chaque connexion
        self._publish_elements()
        self._send_waiting(everything=True)

    def _on_disconnect(self, client, userdata, flags, reason, properties):
        self.connected = False

    def _on_message(self, client, userdata, received):
        message = self._open(received.topic, received.payload)
        kind, _, identifier = received.topic[len(self._prefix):].partition("/")
        if message is None or not identifier:
            return
        if kind == "acks":   # rangé ou refusé, l'envoi n'a plus à être renvoyé
            with self._lock:
                self._waiting.pop(identifier, None)
        elif kind == "commands":
            self._execute(identifier, message)

    def _execute(self, identifier, order):
        with self._lock:
            known = identifier in self._executed
            reply = self._executed.get(identifier)
        if known:   # déjà exécuté : on répond de nouveau, sans recommencer ; en cours : la réponse viendra
            if reply is not None:
                self._publish("replies/" + identifier, reply)
            return
        expires = order.get("expiresAt")
        if expires and datetime.fromisoformat(expires.replace("Z", "+00:00")) < datetime.now(timezone.utc):
            return   # une lampe ne doit pas s'allumer une heure après la demande
        kind, data = order.get("type") or "", dict(order.get("data") or {})
        try:
            if kind in self._element_handlers:
                element = data.pop("element", "")
                if not element:
                    raise Refused("élément manquant")
                result = self._element_handlers[kind](identifier, element, data)
            elif kind in self._handlers:
                result = self._handlers[kind][0](data)
            else:
                raise Refused("ordre inconnu de cette carte")
            reply = None if result is LATER else {"status": "done"}
        except Refused as refusal:
            reply = {"status": "failed", "error": str(refusal)}
        with self._lock:
            if identifier in self._executed:   # répondu par reply pendant la fonction
                return
            self._executed[identifier] = reply
            while len(self._executed) > 32:
                finished = next((key for key, value in self._executed.items() if value is not None), None)
                del self._executed[finished if finished is not None else next(iter(self._executed))]
        if reply is not None:
            self._publish("replies/" + identifier, reply)
