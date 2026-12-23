"""Une lampe qui se décrit elle-même à Kiwibi. / A lamp that describes itself to Kiwibi.

Copiez kiwibi.py et ce fichier sur la carte, puis remplissez les trois réglages ci-dessous.
Copy kiwibi.py and this file to the board, then fill in the three settings below.

Le code de connexion est donné par Kiwibi à la création de l'appareil. Il contient une clé :
ne le publiez pas avec votre programme.
The connection code is given by Kiwibi when the device is created. It holds a key: do not
publish it with your program.
"""

import os
import time

import kiwibi

WIFI_NAME = ""
WIFI_PASSWORD = ""
CODE = ""
# Le certificat racine du serveur (DER), si le code de connexion ne se termine pas par « #… ».
# The server's root certificate (DER), if the connection code does not end with "#…".
AUTHORITY = None
INTERVAL = 60

try:
    import network   # absent de MicroPython pour PC / missing from the PC build of MicroPython
except ImportError:
    network = None
    CODE = os.getenv("KIWIBI_CODE")
    INTERVAL = float(os.getenv("KIWIBI_INTERVAL") or 60)

if network:
    wifi = network.WLAN(network.STA_IF)
    wifi.active(True)
    wifi.connect(WIFI_NAME, WIFI_PASSWORD)
    while not wifi.isconnected():
        time.sleep(1)
    try:
        import ntptime
        ntptime.settime()   # l'heure : sans elle, la carte ne peut pas écarter un ordre trop ancien
    except OSError:
        pass

lamp = {"glow_level": "50", "mood": "warm"}
device = kiwibi.Device(CODE, version="1.0.0", authority=AUTHORITY)


def setting(name):
    """Un réglage : la carte le retient, puis annonce sa nouvelle valeur.
    A setting: the board keeps it, then publishes its new value."""
    def apply(data):
        if "value" not in data:
            raise kiwibi.Refused("valeur absente")
        lamp[name] = data["value"]
        print(name, "=", lamp[name])
        device.set_state({name: lamp[name]})
    return apply


def blink(data):
    print("la lampe clignote / the lamp blinks")


device.describe("desk_lamp", "Lampe de bureau", maker="Atelier", category=kiwibi.Category.LIGHT)
device.describe_measure("glow", "Éclat", unit="lm", decimals=0,
                        about="Lumière émise par la lampe, mesurée par son capteur.")
device.describe_event("knocked", "Lampe renversée", alert=True)
device.on_order("glow_level", setting("glow_level"), name="Intensité", group="Lumière", resend=True,
                parameters=[kiwibi.number("value", 1, 100, "%")])
device.on_order("mood", setting("mood"), name="Ambiance", group="Lumière",
                parameters=[kiwibi.choose("value", (("warm", "Chaude"), ("cold", "Froide")))])
device.on_order("blink", blink, name="Clignoter", group="Lumière", warning="La lampe va clignoter.",
                about="Trois éclats brefs, pour retrouver la lampe.")
# Ses textes en anglais : chaque personne les voit dans sa langue. / Its texts in English: everyone sees them in their language.
K = kiwibi.Key
device.translate("en", {
    K.NAME: "Desk lamp", K.signal("glow"): "Glow", K.about("glow"): "Light given out by the lamp, measured by its sensor.",
    K.signal("knocked"): "Lamp knocked over", K.group("Lumière"): "Light", K.order("glow_level"): "Brightness",
    K.order("mood"): "Mood", K.choice("mood", "value", "warm"): "Warm", K.choice("mood", "value", "cold"): "Cold",
    K.order("blink"): "Blink", K.warning("blink"): "The lamp will blink.",
    K.order_about("blink"): "Three short flashes, to find the lamp.",
})
device.set_state(lamp)
device.start()

measured_at = shown = None
while True:
    device.check()   # ordres reçus, reconnexion, renvois / commands, reconnection, resending
    if device.error and device.error != shown:
        print("Kiwibi :", device.error)
    shown = device.error
    now = time.time()
    if measured_at is None or now - measured_at >= INTERVAL:
        measured_at = now
        # « temperature » appartient au vocabulaire commun de Kiwibi : elle n'a pas à être décrite.
        # "temperature" belongs to Kiwibi's shared vocabulary: no need to describe it.
        device.measure({"glow": 400 + os.urandom(1)[0] % 40, kiwibi.Measure.TEMPERATURE: 21.5})
    time.sleep(0.1)
