"""Une lampe qui se décrit elle-même à Kiwibi : rien n'est à ajouter à son catalogue.

    pip install paho-mqtt cryptography
    KIWIBI_CODE="mqtts://…" python lamp.py

Le code de connexion est donné par Kiwibi à la création de l'appareil. Il contient une clé :
il vient ici d'une variable d'environnement, pas du programme.
"""

import os
import random
import time

import kiwibi

lamp = {"glow_level": "50", "mood": "warm"}
device = kiwibi.Device(os.environ["KIWIBI_CODE"], version="1.0.0")


def setting(name):
    """Un réglage : la carte le retient, puis annonce sa nouvelle valeur."""
    def apply(data):
        if "value" not in data:
            raise kiwibi.Refused("valeur absente")
        lamp[name] = data["value"]
        print(f"{name} = {lamp[name]}", flush=True)
        device.set_state({name: lamp[name]})
    return apply


def blink(data):
    print("la lampe clignote", flush=True)


device.describe("desk_lamp", "Lampe de bureau", maker="Atelier", category=kiwibi.Category.LIGHT)
device.describe_measure("glow", "Éclat", unit="lm", decimals=0,
                        about="Lumière émise par la lampe, mesurée par son capteur.")
device.describe_event("knocked", "Lampe renversée", alert=True)
device.on_order("glow_level", setting("glow_level"), name="Intensité", group="Lumière", resend=True,
                parameters=[kiwibi.number("value", 1, 100, "%")])
device.on_order("mood", setting("mood"), name="Ambiance", group="Lumière",
                parameters=[kiwibi.choose("value", {"warm": "Chaude", "cold": "Froide"})])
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

try:
    while True:
        # « temperature » appartient au vocabulaire commun de Kiwibi : elle n'a pas à être décrite.
        device.measure({"glow": 400 + random.randint(0, 40), kiwibi.Measure.TEMPERATURE: 21.5})
        time.sleep(float(os.environ.get("KIWIBI_INTERVAL", "60")))
except KeyboardInterrupt:
    device.stop()
