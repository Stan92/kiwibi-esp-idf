🇫🇷 [Français](README.md) · 🇬🇧 **English**

# kiwibi-esp-idf

An ESP-IDF component that connects an ESP32 board to **Kiwibi**, a service to monitor and control your devices remotely, from a browser or a phone.

Your program keeps its sensors and actuators. The component handles the rest: connection, encryption, sending, incoming commands, outages.

| The board | Kiwibi |
|---|---|
| sends **measurements**: temperature, humidity, light… | stores them and draws charts |
| reports **events**: motion, open window… | shows them in a log |
| sends **photos** | stores them encrypted, shows them, then deletes them after a configurable delay |
| executes **commands**: switch on, show a message, restart… | displays the right button or form |
| publishes its **settings**: volume, brightness, alarm… | shows them and lets you change them |

> **Project status**: version 0.2, the interface may still change. The Kiwibi server is not public yet. The [message format](#message-format) is described below, so that you can see what the board sends, or write your own server.

## Requirements

- ESP-IDF 5.3 or later. Built with version **6.1.1**; other versions have not been tried.
- An ESP32 board connected to the Internet or to your local network. Tested on **ESP32-P4** and **ESP32-S3**.
- A **connection code**, given by Kiwibi when you add a device.

The comments in the source code are in French.

## Installation

In your project's `main/idf_component.yml`:

```yaml
dependencies:
  kiwibi:
    git: https://github.com/Stan92/kiwibi-esp-idf.git
    path: kiwibi
    version: v0.2.0
```

`idf.py build` then downloads the component, along with Espressif's MQTT client and cJSON.

To work on the component itself, point to your own copy instead: `path: ../path/to/kiwibi-esp-idf/kiwibi`, without the `git` and `version` lines.

## Getting started

```cpp
#include "kiwibi/Client.h"

static kiwibi::Client client;

void Connect(const std::string& code)   // once Wi-Fi is connected
{
    // 1. What the board can do: declare it before Start.
    client.OnOrder("switch", [](const kiwibi::Fields& data) {
        const auto state = data.find("state");
        if (state == data.end())
        {
            return kiwibi::Refused("missing state");   // the reason is shown to the user
        }
        gpio_set_level(GPIO_NUM_2, state->second == "on");
        client.SetState({{"switch", state->second}});
        return kiwibi::Done();
    });

    // 2. The connection. false: the code is invalid.
    client.Start(code, "1.0");
}

void EveryMinute()
{
    client.Measure({{"temperature", 21.4}, {"humidity", 48}});   // 3. Measurements
}

void OnMotion()
{
    client.Report("motion");   // 4. An event
}
```

A complete project, Wi-Fi included, is in [`examples/basic`](examples/basic):

```sh
cd examples/basic
idf.py set-target esp32s3
idf.py menuconfig          # "Example Connection Configuration" for Wi-Fi, "Kiwibi" for the code
idf.py build flash monitor
```

## Functions

| Function | Purpose |
|---|---|
| `OnOrder(name, function)` | declares a command. Kiwibi only offers declared commands, in this order |
| `Start(code, version)` | connects, then reconnects by itself after an outage. `version` is your program's version |
| `Stop()` | announces that the board is leaving, then disconnects. Also call it before a deliberate restart |
| `IsConnected()` | tells whether the board is currently connected |
| `Measure(values)` | sends numbers |
| `Report(name, data)` | reports an event; the data is optional |
| `SendPhoto(id, time, name, data, image, size)` | sends an event with its JPEG photo, 256 KB at most |
| `OnPhotoAnswered(function)` | tells whether a photo was stored or rejected |
| `SetState(values)` | publishes the state of actuators and settings. Sends nothing if nothing changed |

### Names

Names come from the Kiwibi catalogue, where each quantity has its unit, so the unit is never sent.

- **Measurements**: `temperature` (°C), `humidity` (%), `pressure` (hPa), `light` (lux), `sound` (dB), `gas_resistance` (Ω), `gas_level` (%).
- **Events**: `motion`, `gas_alarm`, `window_open`, `air_poor`, `moved`, `person`, `snapshot`.
- **Commands**: `notify`, `drawing`, `switch`, `reboot`, `shutdown`, `ask`, and settings such as `volume`, `brightness` or `alarm`.

Two sensors of the same quantity on one board are told apart with a dot: `temperature.outside`. Adding names to the catalogue does not require changing this component.

### Settings

A setting is a command whose current value is published by the board:

- one parameter: the value is named after the command, `volume` → `40`;
- several: the command name, then the parameter name, `alarm_time` → `07:30`.

Values are text: `on` or `off`, a number, a time such as `07:30`, or days such as `135` for Monday, Wednesday and Friday.

Also call `SetState` when the setting is changed on the board itself: Kiwibi always shows what the board publishes.

### Good to know

- Call `Start`, `Stop`, `Measure`, `Report` and `SendPhoto` from one single task. `SetState` may also be called from a command's function.
- A command's function runs in the MQTT client's task: it must return quickly, and protect whatever it shares with the rest of the program.
- For `reboot`, record the request and restart a little later, so that the reply has time to leave.
- Set the board's clock (SNTP): otherwise Kiwibi uses the time of reception, and the board cannot discard an outdated command.

## During an outage

Measurements and events wait in RAM, with their own time, until Kiwibi confirms that it has stored them. The last 60 are kept, which is one hour at one per minute. Restarting the board clears them.

A message received twice counts only once, and a command that was already executed is not run again (the last 16 are remembered, until the board restarts).

**Photos are the exception**: too large to wait in RAM, they are not kept by the component. Keep them on the board, for instance on a microSD card, and send them again with the same `id` until `OnPhotoAnswered` has given an answer. Send only one at a time.

## Kiwibi stays optional

Without a connection code, do not call `Start`: the board contacts no server and does everything else. Keep to this rule in your programs, and offer a way to forget the connection.

## Security

- The connection is encrypted (TLS) and the server's certificate is verified. An unencrypted `mqtt://` address is refused.
- Each message is **also** encrypted with a secret specific to the board (AES-256-GCM). The MQTT server, and a gateway if there is one, carry it without being able to read or alter it.
- **The connection code contains the board's key.** Never write it to a log or to a Git repository. The best option is to enter it in the board's settings page and keep it in non-volatile storage (NVS).
- Without flash encryption, someone holding the board can read this code. If a board is lost, change its key in Kiwibi.

## Message format

MQTT topics, where `kiwibi` is the root given by the connection code:

| Topic | Direction | Content, once decrypted |
|---|---|---|
| `kiwibi/v1/<board>/status` | board → server, retained | `{"online":true,"version":"1.0","capabilities":["switch"],"state":{"switch":"on"}}` |
| `kiwibi/v1/<board>/telemetry` | board → server | `{"id":"…","at":"2026-12-17T08:30:00Z","values":{"temperature":21.4}}` |
| `kiwibi/v1/<board>/events` | board → server | `{"id":"…","at":"…","type":"motion","data":{}}` |
| `kiwibi/v1/<board>/photos` | board → server | the same JSON as an event, a line feed, then the JPEG image as is |
| `kiwibi/v1/<board>/acks/<id>` | server → board | `{"status":"stored"}` or `{"status":"rejected","reason":"…"}` |
| `kiwibi/v1/<board>/commands/<id>` | server → board | `{"type":"switch","expiresAt":"…","data":{"state":"on"}}` |
| `kiwibi/v1/<board>/replies/<id>` | board → server | `{"status":"done"}` or `{"status":"failed","error":"…"}` |

**Connection code**: `mqtts://<board>:<key>@<address>:<port>/<root>#<certificate>`. The key has 64 characters: the first half is the MQTT password; the second half, never sent, is used to encrypt messages. The certificate, in base64, is omitted if the server has an ordinary public certificate.

**Encryption**: one version byte (1), 12 random bytes, the encrypted message, then a 16-byte tag. The AES key is the SHA-256 hash of the second half of the key. The MQTT topic is authenticated too: a message copied to another topic is rejected.

A command larger than about 4 KB is not read.

## Tests on a PC

The message format and the encryption can be tested without a board, on Linux or WSL, with `gcc` and `g++`:

```sh
kiwibi/host_test/run.sh <cJSON.c folder> <ESP-IDF folder>
```

`cJSON.c` is in the `managed_components` folder of a project that has already been built, such as `examples/basic`.

## License

[MIT](LICENSE)
