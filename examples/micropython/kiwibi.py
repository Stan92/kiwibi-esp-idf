"""Relie une carte sous MicroPython à Kiwibi. / Connects a MicroPython board to Kiwibi.

Un seul fichier, sans dépendance : il contient un petit client MQTT et le chiffrement des
messages (AES-256-GCM, que MicroPython ne fournit pas, écrit ici à partir d'AES seul).
A single file with no dependency: it holds a small MQTT client and the message encryption
(AES-256-GCM, which MicroPython does not provide, written here on top of plain AES).

    device = kiwibi.Device(code, version="1.0.0")
    device.describe("desk_lamp", "Lampe de bureau")
    device.on_order("glow_level", set_level, name="Intensité",
                    parameters=[kiwibi.number("value", 1, 100, "%")])
    device.start()
    while True:
        device.check()          # souvent : ordres reçus, reconnexion, renvois
        time.sleep_ms(100)      # often: incoming commands, reconnection, resending
"""

import binascii
import hashlib
import json
import os
import select
import socket
import ssl
import struct
import time

import cryptolib

KEY_LENGTH = 64        # la clé de la carte : le mot de passe MQTT, puis le secret
RESEND_SECONDS = 60    # sans accusé après ce délai, la mesure est renvoyée
RETRY_SECONDS = 10     # entre deux essais de connexion
KEEP_ALIVE = 60
MAX_WAITING = 20       # envois gardés en mémoire pendant une coupure
MAX_PACKET = 8192      # un message plus long n'est pas lu
MAX_CONTRACT_BYTES = 16 * 1024
SDK_VERSION = "0.10.0"   # celle du dépôt, envoyée à Kiwibi avec celle du programme


# --- Le vocabulaire de Kiwibi / Kiwibi's vocabulary: kiwibi.Category.WATCH rather than "watch" ---
# Ce ne sont que des textes / These are plain strings: a code added to Kiwibi later is written out in full.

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
    """Le rôle principal de la carte, pour son icône. / The board's main role, for its icon (describe(..., category=))."""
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
    """Mesures communes, rien à décrire. / Shared measures, nothing to describe."""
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
    """Événements communs. / Shared events."""
    MOTION = "motion"
    PERSON = "person"
    SNAPSHOT = "snapshot"
    MOVED = "moved"
    WINDOW_OPEN = "window_open"
    AIR_POOR = "air_poor"
    GAS_ALARM = "gas_alarm"


CATEGORIES = ("sensor", "motion", "contact", "camera", "light", "plug", "switch", "climate", "meter",
              "display", "watch", "radio", "speaker", "gateway", "other")


class Refused(Exception):
    """À lever dans la fonction d'un ordre : la raison est montrée à l'utilisateur.
    Raise it from a command handler: the reason is shown to the user."""


# --- Les paramètres d'un ordre / Command parameters ---

def _parameter(kind, code, name=None, required=True, **more):
    described = {"code": code, "kind": kind, "name": name, "required": None if required else False}
    described.update(more)
    return {key: value for key, value in described.items() if value is not None}


def text(code, max_length=None, **more):
    return _parameter("text", code, max=max_length, **more)


def number(code, minimum, maximum, unit=None, **more):
    return _parameter("number", code, min=minimum, max=maximum, unit=unit, **more)


def switch(code, **more):
    """« on » ou « off »."""
    return _parameter("switch", code, **more)


def choose(code, choices, **more):
    """choices : (("warm", "Chaude"), ("cold", "Froide")), 20 au plus / at most."""
    return _parameter("choice", code, choices=[{"code": c, "name": n} for c, n in choices], **more)


def choose_from(code, setting, **more):
    """Les choix sont ceux que la carte annonce dans un réglage (set_state), un par ligne.
    Choices are published by the board in a setting (set_state), one per line."""
    more["from"] = setting
    return _parameter("text", code, **more)


def time_of_day(code, **more):
    """« 07:30 »."""
    return _parameter("time", code, **more)


def days(code, **more):
    """« 12345 » : du lundi (1) au vendredi (5). / Monday (1) to Friday (5)."""
    return _parameter("days", code, **more)


class _Gcm:
    """AES-GCM avec 12 octets au hasard et 16 de contrôle (NIST SP 800-38D).
    Le produit dans GF(2^128) passe par une table de 128 nombres : environ 3 Ko de mémoire,
    contre un calcul quatre fois plus long sans elle."""

    def __init__(self, key):
        self._aes = cryptolib.aes(key, 1)   # 1 : un bloc à la fois (ECB)
        h = int.from_bytes(self._aes.encrypt(bytes(16)), "big")
        self._table = []
        for _ in range(128):
            self._table.append(h)
            h = (h >> 1) ^ 0xE1000000000000000000000000000000 if h & 1 else h >> 1

    def _multiply(self, value):
        result = 0
        table = self._table
        index = 0
        for byte in value.to_bytes(16, "big"):
            if byte:
                for bit in (128, 64, 32, 16, 8, 4, 2, 1):
                    if byte & bit:
                        result ^= table[index]
                    index += 1
            else:
                index += 8
        return result

    def _digest(self, nonce, sealed, extra):
        total = 0
        for part in (extra, sealed):
            for start in range(0, len(part), 16):
                block = part[start:start + 16]
                if len(block) < 16:
                    block = block + bytes(16 - len(block))
                total = self._multiply(total ^ int.from_bytes(block, "big"))
        total = self._multiply(total ^ ((len(extra) * 8) << 64 | len(sealed) * 8))
        mask = int.from_bytes(self._aes.encrypt(nonce + b"\x00\x00\x00\x01"), "big")
        return (total ^ mask).to_bytes(16, "big")

    def _mix(self, nonce, content):
        counters = bytearray()
        for block in range((len(content) + 15) // 16):
            counters += nonce
            counters += struct.pack(">I", block + 2)
        stream = self._aes.encrypt(counters)
        return bytes(a ^ b for a, b in zip(content, stream))

    def close(self, nonce, content, extra):
        sealed = self._mix(nonce, content)
        return sealed + self._digest(nonce, sealed, extra)

    def open(self, nonce, sealed, extra):
        sealed, check = sealed[:-16], sealed[-16:]
        different = 0
        for a, b in zip(self._digest(nonce, sealed, extra), check):
            different |= a ^ b
        return None if different else self._mix(nonce, sealed)


def _text(value):
    value = value.encode()
    return struct.pack(">H", len(value)) + value


def _packet(kind, body):
    length = len(body)
    header = bytearray([kind])
    while True:
        byte = length & 0x7F
        length >>= 7
        header.append(byte | 0x80 if length else byte)
        if not length:
            return bytes(header) + body


class Device:
    def __init__(self, connection_code, version="1.0.0", authority=None, server_name=None):
        """connection_code : le texte donné par Kiwibi à la création de l'appareil. IL CONTIENT UNE
        CLÉ : ne l'écrivez ni dans un journal, ni dans un dépôt.
        authority : le certificat racine du serveur (DER), nécessaire quand le code n'en contient
        pas : MicroPython n'en connaît aucun.

        connection_code: the text given by Kiwibi when the device is created. IT HOLDS A KEY:
        never log or commit it.
        authority: the server's root certificate (DER), needed when the code holds none:
        MicroPython knows no certificate authority.
        server_name : le nom inscrit dans le certificat du serveur, s'il diffère de son adresse
        (MicroPython le contrôle toujours). / the name written in the server's certificate, if it
        differs from its address (MicroPython always checks it)."""
        code, _, pinned = connection_code.strip().partition("#")
        scheme, _, rest = code.partition("://")
        access, _, rest = rest.partition("@")
        address, _, root = rest.partition("/")
        identifier, _, key = access.partition(":")
        host, _, port = address.rpartition(":")
        if scheme != "mqtts" or not identifier or len(key) != KEY_LENGTH or not host or not port.isdigit():
            raise ValueError("code de connexion incorrect / wrong connection code")
        if pinned:
            authority = binascii.a2b_base64(pinned)
        if not authority:
            # Sans certificat à reconnaître, n'importe qui pourrait se faire passer pour le serveur.
            raise ValueError("authority : certificat racine du serveur attendu / root certificate expected")

        self._host, self._port, self._id = host, int(port), identifier
        self._name = server_name or host
        self._authority = authority
        self._password = key[:KEY_LENGTH // 2]
        # Le secret n'est jamais envoyé : son empreinte est la clé de chiffrement.
        self._cipher = _Gcm(hashlib.sha256(key[KEY_LENGTH // 2:].encode()).digest())
        self._prefix = root.strip("/") + "/v1/" + identifier + "/"
        self._version = version

        self._handlers = {}      # ordre -> (fonction, description ou None)
        self._order = []         # les ordres, dans l'ordre d'annonce
        self._contract = None
        self._texts = {}
        self._measures, self._events = [], []
        self._state = {}
        self._waiting = {}       # id -> [adresse, message, heure d'envoi]
        self._sent = []          # les id, du plus ancien au plus récent
        self._executed = []      # (id de l'ordre, réponse déjà donnée)
        self._socket = None
        self._poll = None
        self._started = False
        self._packet_id = 0
        self._tried_at = self._heard_at = self._pinged_at = None
        self.connected = False
        self.error = None        # pourquoi la dernière connexion a échoué / why the last connection failed
        self.last_error = None   # {"code": "dns", "count": 3, "at": …} : envoyée à la liaison suivante / sent with the next connection

    # --- Avant start : ce que la carte sait faire / Before start: what the board can do ---

    def describe(self, model, name, maker=None, category=None, language=None):
        """Le modèle de la carte. C'est cet appel qui fait publier le contrat.
        The board's model. This call is what makes the contract published.
        category : rôle principal, pour l'icône / main role, for the icon (Category.WATCH)."""
        if category and category not in CATEGORIES:
            print("kiwibi : categorie « %s » inconnue de cette version, Kiwibi l'ignorera s'il ne la connait pas non plus" % category)
        self._contract = {"contract": 1, "model": model, "name": name, "maker": maker, "category": category, "language": language}

    def translate(self, language, texts):
        """Les textes de la carte dans une autre langue (« en ») : {Key.signal("glow"): "Glow", ...}.
        language de describe : celle des textes eux-mêmes, le français par défaut.
        The board's texts in another language; describe's language is that of the texts themselves (French by default)."""
        self._texts.setdefault(language, {}).update(texts)

    def describe_measure(self, code, name, unit=None, decimals=1, about=None, confidential=False):
        """about : une phrase de 120 caractères au plus, sans adresse web ni balise.
        about: one sentence, 120 characters at most, with no web address or tag.
        confidential : les valeurs ne vont à aucun service d'IA, sauf si un administrateur l'accepte.
        confidential: values go to no AI service, unless an administrator allows it."""
        self._measures.append({"code": code, "name": name, "unit": unit, "decimals": decimals, "about": about,
                               "confidential": confidential or None})

    def describe_event(self, code, name, alert=False, about=None, confidential=False):
        self._events.append({"code": code, "name": name, "alert": alert or None, "about": about,
                             "confidential": confidential or None})

    def on_order(self, code, handler, name=None, parameters=(), group=None, warning=None, lifetime=None, resend=False,
                 about=None):
        """handler(data) reçoit un dictionnaire de textes. Sans « name », l'ordre doit exister dans
        le vocabulaire commun de Kiwibi. / handler(data) receives a dict of texts. Without "name",
        the command must exist in Kiwibi's shared vocabulary."""
        described = name and {"code": code, "name": name, "group": group, "warning": warning, "lifetime": lifetime,
                              "resend": resend or None, "about": about, "parameters": list(parameters)}
        if code not in self._handlers:
            self._order.append(code)
        self._handlers[code] = (handler, described)

    # --- La liaison / The link ---

    def start(self):
        """Demande la liaison. check() la fait, puis la refait après chaque coupure.
        Asks for the link. check() makes it, then makes it again after each outage."""
        self._started = True
        self.check()

    def stop(self):
        """Kiwibi voit la carte partir, au lieu de constater son silence.
        Kiwibi sees the board leave, instead of noticing its silence."""
        self._started = False
        if self.connected:
            try:
                self._publish("status", {"online": False}, retain=True)
                self._socket.write(b"\xe0\x00")
            except OSError:
                pass
        self._drop()

    def check(self):
        """À appeler souvent : lit les ordres, se reconnecte, renvoie ce qui attend.
        Call it often: reads commands, reconnects, resends what is waiting."""
        if not self._started:
            return
        now = time.time()
        if not self.connected:
            if self._tried_at is None or now - self._tried_at >= RETRY_SECONDS:
                self._tried_at = now
                self._connect()
            return
        try:
            while self._poll.poll(0):
                self._read()
                self._heard_at = now
            if now - self._heard_at > KEEP_ALIVE * 2:
                raise OSError("serveur silencieux")
            if now - self._pinged_at >= KEEP_ALIVE // 3:
                self._pinged_at = now
                self._socket.write(b"\xc0\x00")
            self._send_waiting()
        except OSError:
            self._drop()

    # --- Ce que la carte envoie / What the board sends ---

    def measure(self, values):
        """{"temperature": 21.4}. Hors ligne, les derniers envois attendent en mémoire.
        Offline, the latest messages wait in memory."""
        self._keep("telemetry", {"values": values})

    def report(self, event, data=None):
        """Un événement : « motion ». data : des textes. / An event. data: texts."""
        self._keep("events", {"type": event, "data": data or {}})

    def set_state(self, values):
        """L'état des réglages, montré dans Kiwibi : {"glow_level": "40"}. Des textes.
        N'envoie rien si rien n'a changé. / Sends nothing if nothing changed."""
        changed = False
        for name, value in values.items():
            changed = changed or self._state.get(name) != value
            self._state[name] = value
        if changed and self.connected:
            self._safely(self._publish_status)

    # --- Le reste est interne / The rest is internal ---

    def _drop(self):
        self.connected = False
        if self._socket:
            try:
                self._socket.close()
            except OSError:
                pass
        self._socket = self._poll = None

    def _safely(self, action):
        try:
            action()
        except OSError:
            self._drop()

    def _close(self, kind, message):
        """Chiffre. L'adresse MQTT est contrôlée aussi : un message recopié ailleurs est refusé."""
        nonce = os.urandom(12)
        return b"\x01" + nonce + self._cipher.close(nonce, json.dumps(message).encode(), (self._prefix + kind).encode())

    def _open(self, topic, closed):
        if len(closed) < 29 or closed[0] != 1:
            return None
        content = self._cipher.open(closed[1:13], closed[13:], topic.encode())
        try:
            return None if content is None else json.loads(content)
        except ValueError:
            return None

    def _publish(self, kind, message, retain=False):
        self._packet_id = self._packet_id % 65535 + 1
        body = _text(self._prefix + kind) + struct.pack(">H", self._packet_id) + self._close(kind, message)
        self._socket.write(_packet(0x33 if retain else 0x32, body))

    def _publish_status(self, last_error=None):
        status = {"online": True, "version": self._version, "sdk": SDK_VERSION, "capabilities": self._order, "state": self._state}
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
        contract["measures"] = [clean(measure) for measure in self._measures]
        contract["events"] = [clean(event) for event in self._events]
        contract["orders"] = [clean(self._handlers[code][1]) if self._handlers[code][1] else code for code in self._order]
        if self._texts:
            contract["texts"] = self._texts
        size = len(json.dumps(contract).encode())
        if size > MAX_CONTRACT_BYTES:   # il serait refusé en entier / it would be refused as a whole
            print("kiwibi : contrat de %d octets, Kiwibi le refusera (16 Ko au plus)" % size)
            return
        self._publish("contract", contract, retain=True)

    def _note_error(self, code):
        """Pourquoi la connexion a échoué, jusqu'à la liaison réussie suivante.
        Why the connection failed, until the next successful one."""
        last = self.last_error
        count = last["count"] + 1 if last and last["code"] == code else 1
        self.last_error = {"code": code, "count": count}
        if time.gmtime()[0] >= 2024:   # horloge réglée / clock set
            # Certains portages comptent depuis 2000 / some ports count from 2000.
            self.last_error["at"] = int(time.time()) + (946684800 if time.gmtime(0)[0] == 2000 else 0)

    def _connect(self):
        step = "dns"   # l'étape en cours, pour nommer l'erreur / the current step, to name the error
        try:
            address = socket.getaddrinfo(self._host, self._port)[0][-1]
            step = "mqtt_unreachable"
            plain = socket.socket()
            plain.connect(address)
            step = "tls"
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
            context.load_verify_locations(cadata=self._authority)
            context.verify_mode = ssl.CERT_REQUIRED
            self._socket = context.wrap_socket(plain, server_hostname=self._name)
            step = "mqtt_unreachable"

            # La « dernière volonté » : publiée par le serveur si la carte disparaît sans prévenir.
            will = self._close("status", {"online": False})
            body = (_text("MQTT") + bytes([4, 0xEE]) + struct.pack(">H", KEEP_ALIVE) + _text(self._id)
                    + _text(self._prefix + "status") + struct.pack(">H", len(will)) + will
                    + _text(self._id) + _text(self._password))
            self._socket.write(_packet(0x10, body))
            answer = self._exactly(4)
            if answer[0] != 0x20 or answer[3] != 0:
                step = "mqtt_refused"
                raise OSError("connexion refusee")
            step = None

            topics = b"".join(_text(self._prefix + kind + "/+") + b"\x01" for kind in ("acks", "commands"))
            self._socket.write(_packet(0x82, b"\x00\x01" + topics))
            self._poll = select.poll()
            self._poll.register(self._socket, select.POLLIN)
            self._heard_at = self._pinged_at = time.time()
            self.connected = True
            last_error, self.last_error = self.last_error, None
            self._publish_contract()   # avant l'état : Kiwibi sait ainsi nommer ce que l'état annonce
            self._publish_status(last_error)
            self._send_waiting(everything=True)
            self.error = None
        except (OSError, ValueError) as error:
            self.error = repr(error)
            if step:
                self._note_error(step)
            self._drop()

    def _exactly(self, count):
        data = b""
        while len(data) < count:
            more = self._socket.read(count - len(data))
            if not more:
                raise OSError("liaison coupee")
            data += more
        return data

    def _read(self):
        kind = self._exactly(1)[0]
        length, shift = 0, 0
        while True:
            byte = self._exactly(1)[0]
            length |= (byte & 0x7F) << shift
            shift += 7
            if not byte & 0x80:
                break
        if length > MAX_PACKET:
            raise OSError("message trop long")
        body = self._exactly(length)
        if kind & 0xF0 != 0x30:
            return   # accusés du serveur MQTT : rien à faire
        size = struct.unpack(">H", body[:2])[0]
        topic = body[2:2 + size].decode()
        start = 2 + size
        if kind & 0x06:
            self._socket.write(b"\x40\x02" + body[start:start + 2])   # reçu
            start += 2
        self._received(topic, body[start:])

    def _received(self, topic, closed):
        message = self._open(topic, closed)
        kind, _, identifier = topic[len(self._prefix):].partition("/")
        if message is None or not identifier:
            return
        if kind == "acks":   # rangé ou refusé, l'envoi n'a plus à être renvoyé
            if self._waiting.pop(identifier, None):
                self._sent.remove(identifier)
        elif kind == "commands":
            self._execute(identifier, message)

    def _execute(self, identifier, order):
        for done, reply in self._executed:   # déjà exécuté : on répond de nouveau, sans recommencer
            if done == identifier:
                break
        else:
            if self._expired(order.get("expiresAt")):
                return   # une lampe ne doit pas s'allumer une heure après la demande
            handler = self._handlers.get(order.get("type"), (None, None))[0]
            try:
                if handler is None:
                    raise Refused("ordre inconnu de cette carte")
                handler(order.get("data") or {})
                reply = {"status": "done"}
            except Refused as refusal:
                reply = {"status": "failed", "error": str(refusal)}
            self._executed.append((identifier, reply))
            if len(self._executed) > 8:
                self._executed.pop(0)
        if self.connected:
            self._publish("replies/" + identifier, reply)

    def _clock(self):
        """L'heure, si l'horloge est réglée (ntptime.settime()). / The time, if the clock is set."""
        now = time.gmtime()
        return "%04d-%02d-%02dT%02d:%02d:%02dZ" % now[:6] if now[0] >= 2024 else None

    def _expired(self, limit):
        now = self._clock()
        # Les deux dates sont écrites de la même façon, en temps universel : les comparer comme des textes suffit.
        return bool(limit and now and limit[:19] < now[:19])

    def _keep(self, kind, message):
        identifier = binascii.hexlify(os.urandom(16)).decode()
        message["id"] = identifier
        at = self._clock()   # sans horloge réglée, Kiwibi prend l'heure de réception
        if at:
            message["at"] = at
        if len(self._sent) >= MAX_WAITING:
            del self._waiting[self._sent.pop(0)]   # le plus ancien est perdu
        self._waiting[identifier] = [kind, message, None]
        self._sent.append(identifier)
        if self.connected:
            self._safely(self._send_waiting)

    def _send_waiting(self, everything=False):
        """Un envoi reçu deux fois ne compte qu'une fois : il garde son identifiant."""
        now = time.time()
        for identifier in self._sent:
            entry = self._waiting[identifier]
            if everything or entry[2] is None or now - entry[2] > RESEND_SECONDS:
                entry[2] = now
                self._publish(entry[0], entry[1])
