🇫🇷 [Français](README.md) · 🇬🇧 **English**

# kiwibi-esp-idf

An ESP-IDF component that connects an ESP32 board to [**Kiwibi**](https://github.com/Stan92/kiwibi), a service to monitor and control your devices remotely, from a browser or a phone.

Your program keeps its sensors and actuators. The component handles the rest: connection, encryption, sending, incoming commands, outages.

| The board | Kiwibi |
|---|---|
| sends **measurements**: temperature, humidity, light… | stores them and draws charts |
| reports **events**: motion, open window… | shows them in a log |
| sends **photos** | stores them encrypted, shows them, then deletes them after a configurable delay |
| executes **commands**: switch on, show a message, restart… | displays the right button or form |
| publishes its **settings**: volume, brightness, alarm… | shows them and lets you change them |
| **describes itself**: its model, measurements, commands | builds its page with no prior knowledge |

> **Project status**: version 0.11, the interface may still change. The Kiwibi source code is public: [Stan92/kiwibi](https://github.com/Stan92/kiwibi). The [message format](#message-format) is described below, so that you can see what the board sends, or write your own server.

## Requirements

- ESP-IDF 5.3 or later. Built with version **6.1.1**; other versions have not been tried.
- An ESP32 board connected to the Internet or to your local network. Tested on **ESP32-P4**, **ESP32-S3** and **ESP32-C6**.
- A **connection code**, given by Kiwibi when you add a device.

The comments in the source code are in French.

## Installation

In your project's `main/idf_component.yml`:

```yaml
dependencies:
  kiwibi:
    git: https://github.com/Stan92/kiwibi-esp-idf.git
    path: kiwibi
    version: v0.11.1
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
    client.Start(code, "1.0.0");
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
| `Start(code, version)` | connects, then reconnects by itself after an outage. `version` is your program's version, in the form `1.2.0`: see [Versions](#versions-070) |
| `Stop()` | announces that the board is leaving, then disconnects. Also call it before a deliberate restart |
| `IsConnected()` | tells whether the board is currently connected |
| `Measure(values)` | sends numbers |
| `Report(name, data)` | reports an event; the data is optional |
| `SendPhoto(id, time, name, data, image, size)` | sends an event with its JPEG photo, 256 KB at most |
| `OnPhotoAnswered(function)` | tells whether a photo was stored or rejected |
| `SetState(values)` | publishes the state of actuators and settings. Sends nothing if nothing changed |
| `Describe(model, name, maker)` | publishes the board's [contract](#describing-your-board-the-contract) |
| `SetCategory(category)` | gives the board's main role, for its [icon](#category-060) |
| `SetLanguage(language)`, `Translate(language, texts)` | the language of the board's texts, and their [translations](#languages-080) |
| `OnOrder(name, description, function)` | declares a command and describes it to Kiwibi |
| `DescribeMeasure(…)`, `DescribeEvent(…)` | describes a measurement or an event that is not in the catalogue |
| `DescribeElementKind(…)`, `OnElementOrder(…)` | describes a kind of [element](#objects-behind-the-board-elements-050) (a bulb) and its commands |
| `DescribeElementState(…)`, `SetElementCategory(…)` | describes a [state](#element-states-0110) these objects report, and their icon |
| `SetElements(list)` | announces the list of elements and their state |
| `kiwibi::WatchConnection()` | watches the Wi-Fi to know why the board does not connect; before Wi-Fi |
| `kiwibi::LastConnectionError()` | the last connection error, to show on the board |
| `Reply(command, result)` | answers an element command whose handler returned `Later()` |

### Versions (0.7.0)

The board sends Kiwibi two numbers, shown on its page: **your program's**, given to `Start`, and **this component's**, added by itself.

Give your program a version in the form `1.2.0` (three numbers), in the project's `CMakeLists.txt`, then pass it to `Start`:

```cmake
set(PROJECT_VER "1.2.0")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
```

```cpp
#include "esp_app_desc.h"
kiwibi.Start(code, esp_app_get_description()->version);
```

Without `PROJECT_VER`, ESP-IDF uses the last git commit id (`3628ec0-dirty`). A version of another form is not refused: the component writes it in the board's log, and Kiwibi shows it as it is.

### Names

The names below come from the Kiwibi catalogue, its shared vocabulary, where each quantity has its unit, so the unit is never sent. For everything else, the board [describes itself](#describing-your-board-the-contract).

- **Measurements**: `temperature` (°C), `humidity` (%), `pressure` (hPa), `light` (lux), `sound` (dB), `gas_resistance` (Ω), `gas_level` (%), `chip_temperature` (°C), `storage_free` (%), `battery` (%, 0 to 100), `battery_voltage` (V).
- **Events**: `motion`, `gas_alarm`, `window_open`, `air_poor`, `moved`, `person`, `snapshot`.
- **Commands**: `notify`, `drawing`, `switch`, `reboot`, `shutdown`, `ask`, and settings such as `volume`, `brightness` or `alarm`.

Two sensors of the same quantity on one board are told apart with a dot: `temperature.outside`. Adding names to the catalogue does not require changing this component.

Since 0.6.0, `kiwibi/Vocabulary.h` (included by `Client.h`) provides them as constants: `kiwibi::Measure::Temperature`, `kiwibi::Event::Motion`… A typo does not compile. A name added to Kiwibi after this version is written out in full.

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

## Describing your board: the contract

Without a contract, Kiwibi only knows names from a board: their description must already be in its catalogue. With a contract, **the board describes itself**, and Kiwibi builds its page from that description: the model, measurements with their unit, and for each command the right button, slider, list or form. Nothing has to be added to Kiwibi.

```cpp
// The model. This call is what makes the contract published.
kiwibi.Describe("desk_lamp", "Desk lamp", "Workshop");

// A measurement and an event of this board's own.
kiwibi.DescribeMeasure({"glow", "Glow", "lm", 0});            // code, name, unit, decimals
kiwibi.DescribeEvent({"knocked", "Lamp knocked over", true});  // true: shown as a problem

// A command and its description: name, parameters, group.
kiwibi.OnOrder("glow_level", {"Level", {kiwibi::Number("value", 1, 100, "%")}, "Light"},
               [](const kiwibi::Fields& data) {
                   lamp.Set(atoi(data.at("value").c_str()));
                   kiwibi.SetState({{"glow_level", data.at("value")}});   // a setting: the board reports its value
                   return kiwibi::Done();
               });
kiwibi.OnOrder("mood", {"Mood", {kiwibi::Choose("value", {{"warm", "Warm"}, {"cold", "Cold"}})}, "Light"}, …);
kiwibi.OnOrder("blink", {"Blink", {}, "Light", "The lamp will blink."}, …);   // no parameter: a button

kiwibi.Start(code, "1.0.0");
```

Everything is declared before `Start`. The contract is published on every connection; Kiwibi only reads it again when it has changed.

### Command parameters

| Function | What Kiwibi shows | What the board receives |
|---|---|---|
| `Switch(code)` | a toggle | `on` or `off` |
| `Number(code, min, max, unit)` | a bounded field | a number, as text: `40` |
| `Choose(code, choices)` | buttons or a list, 20 choices at most | the code of the choice |
| `ChooseFrom(code, setting)` | a list whose choices the board publishes itself, one per line, in that setting (`SetState`) | the choice |
| `Text(code, length)` | a text field | the text |
| `Time(code)` | a time picker | `07:30` |
| `Days(code)` | the days of the week | `135`: Monday, Wednesday, Friday |
| `Color(code)` | a colour dot and a picker (0.5.0) | `ff8800`, at full intensity |
| `Of(kind, code)` | a kind newer than this component. A Kiwibi that does not know it shows a text field | depends on the kind |

Each parameter accepts `.Named("Time")`, for a name other than the command's, `.Optional()`, and `.Confidential()` (see below).

A command also has, in this order: a **group** (commands of the same group are shown in the same card), a **warning** to confirm before sending, a **lifetime** in seconds (30 by default: a lamp must not turn on an hour later), and the right to be **sent again** when the board comes back if it got no reply (do not grant it to a reboot). Its description, `about`, is set separately: `info.about = "…";`.

### Descriptions and confidential data (0.4.0)

Kiwibi may hand an account's data to an AI service (its assistant, its digest, the AI app a user links to their account). Two optional fields tell Kiwibi how to treat your board's data:

```cpp
// "about": what is measured, in one sentence.
kiwibi.DescribeMeasure({"gas", "Gas", "kΩ", 0, "Sensor resistance: the higher, the cleaner the air."});
// "confidential": goes to no AI service.
kiwibi.DescribeMeasure({"presence_level", "Presence", "%", 0, "", true});
kiwibi.DescribeEvent({"someone", "Someone", false, "", true});
// A command parameter: its value stays in Kiwibi.
kiwibi::OrderInfo note{"Message", {kiwibi::Text("text", 80).Confidential()}};
note.about = "Shows the text on the board's screen.";
kiwibi.OnOrder("note", note, …);
```

- **`about`** is shown under the chart or the command. **Kiwibi's assistant only reads it once an administrator of the account has read and accepted it**; if your program changes the text, it must be accepted again. One sentence on one line, 120 characters at most, with no web or e-mail address, tag, brace or invisible character. A description that breaks these rules is dropped, without rejecting the rest of the contract; the component says so in the board's log (`Contrat : description de « gas » ecartee…`).
- **`confidential`** keeps the data away from AI services: its values, its events, and the alerts about it. An administrator of the account may open it, device by device. It stays visible in Kiwibi like the rest.
- An older Kiwibi ignores both fields.

### Objects behind the board: elements (0.5.0)

A gateway carries other objects behind it: Zigbee bulbs, for example. Kiwibi shows them in a card of their own, one line per object, with its controls on the line. They are called **elements**.

```cpp
kiwibi.Describe("light_gateway", "Light gateway", "Workshop");

// The kind of object, then its commands. "Lights": the card's title in Kiwibi.
kiwibi.DescribeElementKind("light", "Light", "Lights");
kiwibi::OrderInfo level{"Brightness", {kiwibi::Number("value", 1, 100, "%")}};
level.lifetimeSeconds = 90;   // over the radio, a bulb may take more than a minute to answer
kiwibi.OnElementOrder("light", "brightness", level,
                      [](const std::string& order, const std::string& element, const kiwibi::Fields& data) {
                          zigbee.SetLevel(element, atoi(data.at("value").c_str()), order);   // goes over the radio
                          return kiwibi::Later();   // the answer will come later
                      });

// Later, when the bulb has answered (from any task):
kiwibi.Reply(order, kiwibi::Done());                         // or kiwibi::Refused("bulb unreachable")

// The full list of objects, in their current state: on every change.
kiwibi.SetElements({{"a4c138963672c25b", "light", "Living room", true, {{"on", "on"}, {"brightness", "80"}, {"white", "2700"}}, std::nullopt}});
```

- **`DescribeElementKind(kind, name, group)`** and **`OnElementOrder(kind, code, description, handler)`**: before `Start`, after `Describe`. Kiwibi calls the command `light.brightness`; the handler receives the command's id, the target object's id and the parameters.
- **`Later()`** says the command is on its way: Kiwibi shows it as "Sent" until the answer, given by **`Reply(command, result)`** before its lifetime ends. One answer per command. `Later()` is for element commands only.
- **`SetElements(list)`**: the full list. An object missing from it has been removed. Call it from any task, even before `Start`; it is sent on connection, then on every reconnection, at most once a second, and never when it has not changed. `false`: list refused (64 objects and 16 KB at most, unique ids).
- **An object's id** is stable: lowercase letters, digits and `_`, 40 characters at most, may start with a digit (a bulb's IEEE address fits). The **name** may change, or be empty: Kiwibi then shows the kind and the end of the id, "Light cd12".
- **`reachable`**: empty until the board knows; `false` greys the line out, with the last known state.
- **The state** is keyed by command code. For bulbs, Kiwibi knows `on` (`on` or `off`), `brightness` (1 to 100), `white` (in kelvins) and `color` (`ff8800`, without intensity): only one of the last two is in effect. The `name` and `remove` commands go into the line's menu; give `remove` a warning.
- **`Color(code)`**: a colour parameter, six lowercase hexadecimal digits. Kiwibi brings it to full intensity.
- **Kiwibi's assistant** reads the objects' names, but not their state, unless an administrator opens it. Mark the name parameter and the "unreachable" event as confidential.
- **Limits**: 8 kinds, 16 commands per kind.

### Element states (0.11.0)

A sensor reports states that Kiwibi cannot set: a door is open, a battery is at 85%. The board describes them, and Kiwibi shows them **without knowing that sensor beforehand**.

```cpp
kiwibi.DescribeElementKind("door", "Door", "Doors");
kiwibi.SetElementCategory("door", kiwibi::Category::Contact);   // its icon
kiwibi.DescribeElementState("door", {"Door", kiwibi::Choose("contact", {{"open", "Open"}, {"closed", "Closed"}})});
kiwibi.DescribeElementState("door", {"Battery", kiwibi::Number("battery", 0, 100, "%")});
kiwibi.DescribeElementState("door", {"Battery to replace", kiwibi::Switch("battery_low"), true});   // true: an alert

// Kiwibi shows "Open · Battery 85%".
kiwibi.SetElements({{"24d660fffe000001", "door", "Entrance", true, {{"contact", "open"}, {"battery", "85"}, {"battery_low", "off"}}, std::nullopt}});
```

- **Before `Start`**, after `DescribeElementKind`. They are shown in the order of the calls.
- **A choice** is shown by its name alone ("Open"); a number or a text, with the name of the state ("Battery 85%").
- **An alert** (`Switch` only) is shown in red when it is `on`, and not at all when it is `off`.
- **A value the board does not know yet** is simply not announced: Kiwibi shows nothing for it.
- The limits given to `Number` are not used here. At most **16 states** per kind.
- An older Kiwibi ignores these descriptions.

### Category (0.6.0)

The board's main role, for its icon in Kiwibi. **One per board**, even if it does several things: a watch that plays the radio stays a watch, and its radio appears on its page with its commands.

```cpp
kiwibi.Describe("round", "Round watch");
kiwibi.SetCategory(kiwibi::Category::Watch);
```

| Code | Constant | For |
|---|---|---|
| `sensor` | `Category::Sensor` | sensor: temperature, humidity, air… |
| `motion` | `Category::Motion` | presence detector |
| `contact` | `Category::Contact` | door or window opening |
| `camera` | `Category::Camera` | camera |
| `light` | `Category::Light` | lamp, bulb |
| `plug` | `Category::Plug` | smart plug |
| `switch` | `Category::Switch` | switch, relay |
| `climate` | `Category::Climate` | heating, air conditioning, ventilation |
| `meter` | `Category::Meter` | electricity or water meter |
| `display` | `Category::Display` | screen |
| `watch` | `Category::Watch` | watch, clock |
| `radio` | `Category::Radio` | radio |
| `speaker` | `Category::Speaker` | speaker, doorbell |
| `gateway` | `Category::Gateway` | gateway to other devices |
| `other` | `Category::Other` | other |

- **Optional**: without it, Kiwibi guesses from the measurements, events and commands. An administrator can also choose it in Kiwibi; the board's own category wins.
- **An unknown category** blocks nothing: Kiwibi ignores it and accepts the contract. The component reports it in the board's log (`ContractWarnings`).
- A Kiwibi that does not know categories yet ignores this field.

### Languages (0.8.0)

Everyone sees Kiwibi in their own language (French or English). The board's texts too, if it translates them: names, parameters, choices, warnings, groups, element kinds and descriptions.

```cpp
namespace Key = kiwibi::Key;
kiwibi.SetLanguage("fr");   // the language of the texts written above; French if nothing is said
kiwibi.Translate("en", {{Key::Name(), "Desk lamp"},
                        {Key::Signal("glow"), "Glow"},
                        {Key::About("glow"), "Light given out, measured by the lamp's sensor."},
                        {Key::Group("Lumière"), "Light"},
                        {Key::Order("mood"), "Mood"},
                        {Key::Choice("mood", "value", "warm"), "Warm"}});
```

| Key | The text |
|---|---|
| `Key::Name()` | the model's name (`Describe`) |
| `Key::Signal(code)`, `Key::About(code)` | a measurement's or event's name, its description |
| `Key::Order(code)`, `Key::OrderAbout(code)`, `Key::Warning(code)` | a command's name, its description, its warning |
| `Key::Parameter(command, parameter)`, `Key::Choice(command, parameter, choice)` | a parameter's or a choice's name |
| `Key::Group(name)` | a group of commands, by its name in the board's language |
| `Key::Kind(kind)`, `Key::Order("light.on")` | an element kind, one of its commands |
| `Key::State(kind, state)`, `Key::StateChoice(kind, state, choice)` | a state of that kind, one of its choices |

- **Optional**: what is not translated stays in the board's language.
- **The shared vocabulary is already translated** by Kiwibi: `temperature`, `reboot`… need nothing.
- A key that names no text, or a translation into the board's own language, is ignored without refusing the contract; the component reports it in the log (`ContractWarnings`).
- A translated description follows the same rule as the others (120 characters, no address or tag). If one of them changes, the consent given to the assistant lapses, as for the original description.
- Translations count towards the contract's 16 KB.
- An older Kiwibi ignores these two fields.

### Rules

- **Codes**: lowercase without accents, digits and `_`, a letter first, 40 characters at most. They are only valid for your board: two developers can pick the same one without clashing.
- **The shared vocabulary stays shared.** `temperature`, `humidity`, `motion`… keep the same meaning and unit everywhere: no need to describe them, and a different description is ignored. A command declared without a description (`OnOrder(name, function)`) also refers to that vocabulary.
- **Limits**: 16 KB for the contract, 64 measurements and events, 64 commands, 10 parameters per command, names of 60 characters on one line, units of 12 characters.
- **An incorrect contract is rejected as a whole**, and Kiwibi keeps the previous one. So check codes and limits. Beyond 16 KB, the component does not send it and says so in the board's log.
- **A program without `Describe`** publishes no contract: Kiwibi then forgets the one of a previous program.
- Names are shown as they are, in the board's language, unless they are [translated](#languages-080).

### In another language

The contract is just one more message: any program that speaks MQTT and can encrypt with AES-256-GCM can connect to Kiwibi, following the [message format](#message-format). Each folder below holds a small client and the same self-describing lamp.

| Folder | For | Dependencies | Tried |
|---|---|---|---|
| [`examples/python`](examples/python) | a computer, a Raspberry Pi. Also `gateway.py`: a gateway and two fake bulbs, for elements (0.5.0) | `paho-mqtt`, `cryptography` | against a Kiwibi server, on a PC |
| [`examples/dotnet`](examples/dotnet) | .NET 10: computer, Raspberry Pi, service | `MQTTnet` | against a Kiwibi server, on a PC |
| [`examples/micropython`](examples/micropython) | a board running MicroPython (tried with version 1.29) | none: a single file | against a Kiwibi server, with the PC build of MicroPython; not on a board |

```sh
# Python
pip install paho-mqtt cryptography
KIWIBI_CODE="mqtts://…" python lamp.py

# .NET
KIWIBI_CODE="mqtts://…" dotnet run
```

In these clients, the category is an argument of `describe`: `describe("desk_lamp", "Desk lamp", category=kiwibi.Category.LIGHT)`; in .NET, `Describe(…, category: Category.Light)`. The same constants exist for measurements and events (`kiwibi.Measure.TEMPERATURE`, `Measure.Temperature`). `about` and `confidential` are keyword arguments: `describe_measure("glow", "Glow", about="…", confidential=True)`, `number("value", 1, 9, confidential=True)`; in .NET, `DescribeMeasure(…, about: "…", confidential: true)`, `Parameter.Number(…) with { Confidential = true }` and `new OrderInfo(…) { About = "…" }`. The language is also an argument of `describe` (`language="en"`); translations go through `translate("en", {kiwibi.Key.signal("glow"): "Glow"})`, in .NET `Translate("en", new Dictionary<string, string> { [Key.Signal("glow")] = "Glow" })`. Beyond 16 KB, they do not send the contract and print a message.

With MicroPython, copy `kiwibi.py` and `lamp.py` to the board, then fill in the Wi-Fi and the connection code at the top of `lamp.py`. Three differences from the other clients:

- **`device.check()` is called often**, in the program's loop: it reads commands, reconnects and resends what is waiting.
- **The server's certificate must be provided** (`authority=`, in DER format) when the connection code holds none: MicroPython knows no certificate authority. Without it, the client refuses to connect rather than trust anyone.
- **Encryption is computed in Python**, since MicroPython has no AES-GCM: expect a fraction of a second per message on a board, and about 3 KB of memory.

### The board's health (0.9.0)

Nothing to write: the component does it, so Kiwibi can tell whether a board crashes or has a weak Wi-Fi signal ("Fleet status" page).

- **At each startup**, the `restarted` event (`Event::Restarted`), with the reason in `reason`: `power_on`, `software` (restart asked by the program), `crash`, `watchdog` (program stuck), `brownout` (voltage too low), `sleep` (woken from deep sleep), `button` (reset button), `unknown`. It is kept like any event and sent at the first connection.
- **In the status** (`health`), at connection and then every 5 minutes: the Wi-Fi signal in dBm (`wifi`, absent without Wi-Fi), the seconds since startup (`uptime`) and the lowest free memory since startup, in bytes (`lowest_heap`).
- The Python, .NET and MicroPython examples send neither: these fields are optional. An older Kiwibi ignores them.

### The hardware (0.11.0)

Nothing to write here either. In the status, `hardware` gives the chip and its revision, the number of cores, the flash size in MB, the ESP-IDF version and the build day: `{"chip":"ESP32-C6","revision":"0.2","cores":1,"flash_mb":8,"idf":"v6.1.1","built":"2026-12-28"}`. The brand of the board is not there: the chip does not know it.

An element can also carry the brand and model that the object gives about itself, as a Zigbee sensor does: `element.maker = "SONOFF"; element.model = "SNZB-04P";`. Leave them empty if the object does not give them.

Only the Kiwibi administration shows this information.

### Why the board could not connect (0.10.0)

When a board cannot reach Kiwibi, Kiwibi cannot know why: the board does not talk to it. So the component keeps the last connection error and sends it with the next successful connection, once, in `health.last_error`: `{"code":"wifi_password","count":37,"at":1798224291}` (`at`: Unix seconds, absent if the board did not know the time).

| Code | What happened |
|---|---|
| `wifi_not_found` | Wi-Fi network not found (name, 2.4 GHz band, distance) |
| `wifi_password` | Wi-Fi password refused |
| `no_ip` | joined the Wi-Fi, but got no IP address within 30 s |
| `dns` | server name not found |
| `tls` | encrypted link refused (certificate, board's clock) |
| `mqtt_refused` | Kiwibi refuses the key (board unlinked, new key created) |
| `mqtt_unreachable` | server unreachable |

```cpp
nvs_flash_init();
esp_event_loop_create_default();
kiwibi::WatchConnection();   // before Wi-Fi: otherwise its startup errors are not seen
// … connect the Wi-Fi, then kiwibi.Start(…) …

// On the board's web page or screen, when Kiwibi cannot be reached:
if (const auto last = kiwibi::LastConnectionError())
{
    printf("%s, %u times\n", kiwibi::CodeOf(last->error), static_cast<unsigned>(last->count));
}
```

- `Start` also calls `WatchConnection`: without the call before Wi-Fi, only the errors after `Start` are seen.
- The error is kept in non-volatile storage (NVS namespace `kiwibi`), even across restarts: written at the 1st, 2nd, 4th, 8th… repetition, so as not to wear the flash. Without `nvs_flash_init()`, it stays in RAM.
- While the board has no IP address, failures to reach the server are not recorded: the cause is already the Wi-Fi.
- Python, .NET and MicroPython fill the same field with what they know (`dns`, `tls`, `mqtt_refused`, `mqtt_unreachable`), in memory only: `last_error` (Python, MicroPython) or `LastError` (.NET).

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
| `kiwibi/v1/<board>/status` | board → server, retained | `{"online":true,"version":"1.0.0","sdk":"0.11.1","capabilities":["switch"],"state":{"switch":"on"},"health":{"wifi":-61,"uptime":3600,"lowest_heap":51200}}`; `health` is optional |
| `kiwibi/v1/<board>/contract` | board → server, retained | the contract, see below. `status` then carries `"contract":1` |
| `kiwibi/v1/<board>/elements` | board → server, retained | `[{"id":"a4c1…","kind":"light","name":"Living room","reachable":true,"state":{"on":"on"}}]`; an element command arrives as `{"type":"light.on","data":{"element":"a4c1…","value":"on"}}` |
| `kiwibi/v1/<board>/telemetry` | board → server | `{"id":"…","at":"2026-12-17T08:30:00Z","values":{"temperature":21.4}}` |
| `kiwibi/v1/<board>/events` | board → server | `{"id":"…","at":"…","type":"motion","data":{}}` |
| `kiwibi/v1/<board>/photos` | board → server | the same JSON as an event, a line feed, then the JPEG image as is |
| `kiwibi/v1/<board>/acks/<id>` | server → board | `{"status":"stored"}` or `{"status":"rejected","reason":"…"}` |
| `kiwibi/v1/<board>/commands/<id>` | server → board | `{"type":"switch","expiresAt":"…","data":{"state":"on"}}` |
| `kiwibi/v1/<board>/replies/<id>` | board → server | `{"status":"done"}` or `{"status":"failed","error":"…"}` |

**Connection code**: `mqtts://<board>:<key>@<address>:<port>/<root>#<certificate>`. The key has 64 characters: the first half is the MQTT password; the second half, never sent, is used to encrypt messages. The certificate, in base64, is omitted if the server has an ordinary public certificate.

**Encryption**: one version byte (1), 12 random bytes, the encrypted message, then a 16-byte tag. The AES key is the SHA-256 hash of the second half of the key. The MQTT topic is authenticated too: a message copied to another topic is rejected.

**Contract**: empty fields may be left out; a bare code in a list refers to the shared vocabulary.

```json
{ "contract": 1, "model": "desk_lamp", "name": "Desk lamp", "maker": "Workshop", "category": "light",
  "measures": [{ "code": "glow", "name": "Glow", "unit": "lm", "decimals": 0, "about": "Light given off by the lamp." },
               { "code": "presence_level", "name": "Presence", "unit": "%", "decimals": 0, "confidential": true }],
  "events":   [{ "code": "knocked", "name": "Lamp knocked over", "alert": true }],
  "orders":   [{ "code": "glow_level", "name": "Level", "group": "Light", "warning": null, "lifetime": 30, "resend": true,
                 "parameters": [{ "code": "value", "kind": "number", "name": "Level", "required": true,
                                  "min": 1, "max": 100, "unit": "%", "choices": [], "from": null, "confidential": false }],
                 "about": "Sets the light from 1 to 100 %." },
               "reboot"] }
```

`about` (measurement, event, command) and `confidential` (measurement, event, parameter) are described above, in "Descriptions and confidential data".

`kind`: `text`, `number`, `choice` (with `choices`: `[{"code":"warm","name":"Warm"}]`), `switch`, `time`, `days`. An unknown kind is handled as text.

A command larger than about 4 KB is not read.

## Tests on a PC

The message format and the encryption can be tested without a board, on Linux or WSL, with `gcc` and `g++`:

```sh
kiwibi/host_test/run.sh <cJSON.c folder> <ESP-IDF folder>
```

`cJSON.c` is in the `managed_components` folder of a project that has already been built, such as `examples/basic`.

## License

[MIT](LICENSE)
