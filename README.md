🇫🇷 **Français** · 🇬🇧 [English](README.en.md)

# kiwibi-esp-idf

Un composant ESP-IDF qui relie une carte ESP32 à **Kiwibi**, un service pour suivre et commander ses appareils à distance, depuis un navigateur ou un téléphone.

Votre programme garde ses capteurs et ses actionneurs. Le composant s'occupe du reste : connexion, chiffrement, envois, ordres reçus, coupures.

| La carte | Kiwibi |
|---|---|
| envoie des **mesures** : température, humidité, lumière… | les range et trace leurs courbes |
| signale des **événements** : mouvement, fenêtre ouverte… | les montre dans un journal |
| envoie des **photos** | les garde chiffrées, les montre, puis les efface après un délai réglable |
| exécute des **ordres** : allumer, afficher un message, redémarrer… | montre le bouton ou le formulaire qui convient |
| annonce ses **réglages** : volume, luminosité, réveil… | les affiche et permet de les changer |

> **État du projet** : version 0.2, l'interface peut encore changer. Le serveur Kiwibi n'est pas encore public. Le [format des messages](#format-des-messages) est décrit plus bas, pour comprendre ce que la carte envoie ou écrire votre propre serveur.

## Ce qu'il faut

- ESP-IDF 5.3 ou plus récent. Compilé avec la version **6.1.1** ; les autres n'ont pas été essayées.
- Une carte ESP32 avec une connexion à Internet ou au réseau local. Essayé sur **ESP32-P4** et **ESP32-S3**.
- Un **code de connexion**, donné par Kiwibi quand on y ajoute un appareil.

## Installation

Dans le fichier `main/idf_component.yml` de votre projet :

```yaml
dependencies:
  kiwibi:
    git: https://github.com/Stan92/kiwibi-esp-idf.git
    path: kiwibi
    version: v0.2.0
```

`idf.py build` télécharge alors le composant, ainsi que le client MQTT et cJSON d'Espressif.

Pour travailler sur le composant lui-même, indiquez plutôt votre copie : `path: ../chemin/vers/kiwibi-esp-idf/kiwibi`, sans les lignes `git` et `version`.

## Premiers pas

```cpp
#include "kiwibi/Client.h"

static kiwibi::Client client;

void Connecter(const std::string& code)   // une fois le Wi-Fi connecté
{
    // 1. Ce que la carte sait faire : à déclarer avant Start.
    client.OnOrder("switch", [](const kiwibi::Fields& data) {
        const auto state = data.find("state");
        if (state == data.end())
        {
            return kiwibi::Refused("état absent");   // la raison est montrée à l'utilisateur
        }
        gpio_set_level(GPIO_NUM_2, state->second == "on");
        client.SetState({{"switch", state->second}});
        return kiwibi::Done();
    });

    // 2. La liaison. false : le code est incorrect.
    client.Start(code, "1.0");
}

void ChaqueMinute()
{
    client.Measure({{"temperature", 21.4}, {"humidity", 48}});   // 3. Des mesures
}

void SurMouvement()
{
    client.Report("motion");   // 4. Un événement
}
```

Un projet complet, Wi-Fi compris, se trouve dans [`examples/basic`](examples/basic) :

```sh
cd examples/basic
idf.py set-target esp32s3
idf.py menuconfig          # « Example Connection Configuration » pour le Wi-Fi, « Kiwibi » pour le code
idf.py build flash monitor
```

## Les fonctions

| Fonction | Rôle |
|---|---|
| `OnOrder(nom, fonction)` | déclare un ordre. Kiwibi ne propose que les ordres déclarés, dans cet ordre |
| `Start(code, version)` | se connecte, puis se reconnecte seul après une coupure. `version` est celle de votre programme |
| `Stop()` | annonce le départ, puis coupe la liaison. À appeler aussi avant un redémarrage voulu |
| `IsConnected()` | dit si la carte est reliée en ce moment |
| `Measure(valeurs)` | envoie des nombres |
| `Report(nom, données)` | signale un événement ; les données sont facultatives |
| `SendPhoto(id, heure, nom, données, image, taille)` | envoie un événement et sa photo JPEG, de 256 Ko au plus |
| `OnPhotoAnswered(fonction)` | dit si une photo a été rangée ou refusée |
| `SetState(valeurs)` | annonce l'état des actionneurs et des réglages. N'envoie rien si rien n'a changé |

### Les noms

Les noms sont ceux du catalogue de Kiwibi, où chaque grandeur a son unité : elle n'est donc jamais envoyée.

- **Mesures** : `temperature` (°C), `humidity` (%), `pressure` (hPa), `light` (lux), `sound` (dB), `gas_resistance` (Ω), `gas_level` (%).
- **Événements** : `motion`, `gas_alarm`, `window_open`, `air_poor`, `moved`, `person`, `snapshot`.
- **Ordres** : `notify`, `drawing`, `switch`, `reboot`, `shutdown`, `ask`, et des réglages comme `volume`, `brightness` ou `alarm`.

Deux capteurs de la même grandeur sur une carte se distinguent par un point : `temperature.outside`. En ajouter au catalogue ne demande pas de modifier ce composant.

### Les réglages

Un réglage est un ordre dont la carte annonce la valeur :

- un seul paramètre : la valeur porte le nom de l'ordre, `volume` → `40` ;
- plusieurs : le nom de l'ordre, puis celui du paramètre, `alarm_time` → `07:30`.

Les valeurs sont du texte : `on` ou `off`, un nombre, une heure `07:30`, ou des jours `135` pour lundi, mercredi et vendredi.

Appelez `SetState` aussi quand le réglage change sur la carte elle-même : Kiwibi montre toujours ce que la carte annonce.

### À savoir

- `Start`, `Stop`, `Measure`, `Report` et `SendPhoto` s'appellent depuis une seule et même tâche. `SetState` peut aussi l'être depuis la fonction d'un ordre.
- La fonction d'un ordre s'exécute dans la tâche du client MQTT : elle doit rendre la main vite, et protéger ce qu'elle partage avec le reste du programme.
- Pour `reboot`, notez la demande et redémarrez un peu plus tard, afin que la réponse ait le temps de partir.
- Mettez la carte à l'heure (SNTP) : sinon, Kiwibi prend l'heure de réception, et la carte ne peut pas écarter un ordre trop ancien.

## Pendant une coupure

Les mesures et les événements attendent en mémoire vive, avec leur heure, jusqu'à ce que Kiwibi confirme qu'il les a rangés. Les 60 derniers envois sont gardés, soit une heure à un envoi par minute. Un redémarrage de la carte les efface.

Un envoi reçu deux fois ne compte qu'une fois, et un ordre déjà exécuté n'est pas recommencé (les 16 derniers sont retenus, jusqu'au redémarrage).

**Les photos font exception** : trop grosses pour attendre en mémoire vive, elles ne sont pas gardées par le composant. Gardez-les sur la carte, par exemple sur une microSD, et renvoyez-les avec le même `id` tant que `OnPhotoAnswered` n'a pas donné de réponse. Envoyez-en une seule à la fois.

## Kiwibi reste facultatif

Sans code de connexion, n'appelez pas `Start` : la carte ne contacte aucun serveur et fait tout le reste. Gardez cette règle dans vos programmes, et proposez un moyen d'oublier la liaison.

## Sécurité

- La liaison est chiffrée (TLS) et le certificat du serveur vérifié. Une adresse non chiffrée, `mqtt://`, est refusée.
- Chaque message est **aussi** chiffré avec un secret propre à la carte (AES-256-GCM). Le serveur MQTT et une éventuelle passerelle le transportent sans pouvoir le lire ni le modifier.
- **Le code de connexion contient la clé de la carte.** Ne l'écrivez ni dans un journal, ni dans un dépôt Git. Le mieux est de le saisir dans la page de réglages de la carte et de le garder en mémoire permanente (NVS).
- Sans chiffrement de la mémoire flash, une personne qui a la carte en main peut lire ce code. Si une carte est perdue, changez sa clé dans Kiwibi.

## Format des messages

Adresses MQTT, où `kiwibi` est la racine donnée par le code de connexion :

| Adresse | Sens | Contenu, une fois déchiffré |
|---|---|---|
| `kiwibi/v1/<carte>/status` | carte → serveur, gardé | `{"online":true,"version":"1.0","capabilities":["switch"],"state":{"switch":"on"}}` |
| `kiwibi/v1/<carte>/telemetry` | carte → serveur | `{"id":"…","at":"2026-12-17T08:30:00Z","values":{"temperature":21.4}}` |
| `kiwibi/v1/<carte>/events` | carte → serveur | `{"id":"…","at":"…","type":"motion","data":{}}` |
| `kiwibi/v1/<carte>/photos` | carte → serveur | le même JSON qu'un événement, un retour à la ligne, puis l'image JPEG telle quelle |
| `kiwibi/v1/<carte>/acks/<id>` | serveur → carte | `{"status":"stored"}` ou `{"status":"rejected","reason":"…"}` |
| `kiwibi/v1/<carte>/commands/<id>` | serveur → carte | `{"type":"switch","expiresAt":"…","data":{"state":"on"}}` |
| `kiwibi/v1/<carte>/replies/<id>` | carte → serveur | `{"status":"done"}` ou `{"status":"failed","error":"…"}` |

**Code de connexion** : `mqtts://<carte>:<clé>@<adresse>:<port>/<racine>#<certificat>`. La clé a 64 caractères : la première moitié est le mot de passe MQTT ; la seconde, jamais envoyée, sert à chiffrer les messages. Le certificat, en base64, est absent si le serveur a un certificat public ordinaire.

**Chiffrement** : un octet de version (1), 12 octets tirés au hasard, le message chiffré, puis 16 octets de contrôle. La clé AES est l'empreinte SHA-256 de la seconde moitié de la clé. L'adresse MQTT est contrôlée elle aussi : un message recopié vers une autre adresse est refusé.

Un ordre de plus de 4 Ko environ n'est pas lu.

## Essais sur PC

Le format des messages et le chiffrement s'essaient sans carte, sous Linux ou WSL, avec `gcc` et `g++` :

```sh
kiwibi/host_test/run.sh <dossier de cJSON.c> <dossier d'ESP-IDF>
```

`cJSON.c` se trouve dans `managed_components` d'un projet déjà compilé, par exemple `examples/basic`.

## Licence

[MIT](LICENSE)
