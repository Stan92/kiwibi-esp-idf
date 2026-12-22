"""Une passerelle d'ampoules, pour essayer les éléments sans matériel : deux fausses ampoules,
dont une injoignable. Kiwibi montre une ligne par ampoule, dans une carte « Ampoules ».

    pip install paho-mqtt cryptography
    KIWIBI_CODE="mqtts://…" python gateway.py

Comme une vraie ampoule Zigbee, chacune met un peu de temps à répondre : la fonction de l'ordre
rend kiwibi.LATER, puis la passerelle répond elle-même, par device.reply.
"""

import os
import threading
import time

import kiwibi

DELAY = 2.0   # le temps que met une fausse ampoule à répondre

lock = threading.Lock()
lights = {
    "a4c138963672c25b": {"name": "Salon", "reachable": True, "state": {"on": "on", "brightness": "80", "white": "2700"}},
    "0017880104abcd12": {"name": "", "reachable": False, "state": {"on": "off", "brightness": "50"}},
}
device = kiwibi.Device(os.environ["KIWIBI_CODE"], version="1.0.0")


def announce():
    """La liste complète : une ampoule absente a été retirée."""
    with lock:
        elements = [{"id": key, "kind": "light", **light} for key, light in lights.items()]
    device.set_elements(elements)


def command(code):
    """Un ordre à une ampoule : il part sur la radio, la réponse vient plus tard."""
    def send(order, element, data):
        with lock:
            if element not in lights:
                raise kiwibi.Refused("ampoule inconnue")
        threading.Timer(DELAY, answer, (order, element, code, data.get("value", ""))).start()
        return kiwibi.LATER
    return send


def answer(order, element, code, value):
    with lock:
        light = lights.get(element)
        if light is None:
            error = "ampoule inconnue"
        elif code == "remove":
            del lights[element]
            error = None
        elif code == "name":
            light["name"] = value[:40]
            error = None
        elif not light["reachable"]:
            error = "ampoule injoignable"
        else:
            light["state"][code] = value
            # Blanc ou couleur : un seul des deux est en vigueur.
            light["state"].pop({"white": "color", "color": "white"}.get(code, ""), None)
            error = None
    print(f"{element} {code}={value} : {error or 'fait'}", flush=True)
    if error is None:
        announce()   # la liste d'abord : la page montre le nouvel état au moment de la réponse
    device.reply(order, error)


device.describe("light_gateway", "Passerelle d'ampoules", maker="Atelier", category=kiwibi.Category.GATEWAY)
device.describe_measure("signal", "Signal Wi-Fi", unit="dBm", decimals=0)
device.describe_event("light_lost", "Ampoule injoignable", confidential=True)
device.describe_element_kind("light", "Ampoule", group="Ampoules")
for code, name, parameters in [
    ("on", "Allumée", [kiwibi.switch("value")]),
    ("brightness", "Luminosité", [kiwibi.number("value", 1, 100, "%")]),
    ("white", "Blanc", [kiwibi.number("value", 2000, 6536, "K")]),
    ("color", "Couleur", [kiwibi.color("value")]),
]:
    device.on_element_order("light", code, command(code), name, parameters, lifetime=90)
device.on_element_order("light", "name", command("name"), "Nom",
                        [kiwibi.text("value", 40, required=False, confidential=True)], lifetime=30)
device.on_element_order("light", "remove", command("remove"), "Retirer", lifetime=30,
                        warning="L'ampoule sera oubliée par la passerelle.")
announce()
device.start()

try:
    reported = False
    while True:
        if device.connected and not reported:
            device.report("light_lost", {"element": "0017880104abcd12"})   # une fois, au passage à injoignable
            reported = True
        device.measure({"signal": -58})
        time.sleep(float(os.environ.get("KIWIBI_INTERVAL", "60")))
except KeyboardInterrupt:
    device.stop()
