🇫🇷 **Français** · 🇬🇧 [English](README.en.md)

# kiwibi-esp-idf

Un composant ESP-IDF qui relie une carte ESP32 à [**Kiwibi**](https://github.com/Stan92/kiwibi), un service pour suivre et commander ses appareils à distance, depuis un navigateur ou un téléphone.

Votre programme garde ses capteurs et ses actionneurs. Le composant s'occupe du reste : connexion, chiffrement, envois, ordres reçus, coupures.

| La carte | Kiwibi |
|---|---|
| envoie des **mesures** : température, humidité, lumière… | les range et trace leurs courbes |
| signale des **événements** : mouvement, fenêtre ouverte… | les montre dans un journal |
| envoie des **photos** | les garde chiffrées, les montre, puis les efface après un délai réglable |
| exécute des **ordres** : allumer, afficher un message, redémarrer… | montre le bouton ou le formulaire qui convient |
| annonce ses **réglages** : volume, luminosité, réveil… | les affiche et permet de les changer |
| **se décrit elle-même** : son modèle, ses mesures, ses ordres | construit sa page sans rien connaître d'avance |

> **État du projet** : version 0.11, l'interface peut encore changer. Le code de Kiwibi est public : [Stan92/kiwibi](https://github.com/Stan92/kiwibi). Le [format des messages](#format-des-messages) est décrit plus bas, pour comprendre ce que la carte envoie ou écrire votre propre serveur.

## Ce qu'il faut

- ESP-IDF 5.3 ou plus récent. Compilé avec la version **6.1.1** ; les autres n'ont pas été essayées.
- Une carte ESP32 avec une connexion à Internet ou au réseau local. Essayé sur **ESP32-P4**, **ESP32-S3** et **ESP32-C6**.
- Un **code de connexion**, donné par Kiwibi quand on y ajoute un appareil.

## Installation

Dans le fichier `main/idf_component.yml` de votre projet :

```yaml
dependencies:
  kiwibi:
    git: https://github.com/Stan92/kiwibi-esp-idf.git
    path: kiwibi
    version: v0.11.1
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
    client.Start(code, "1.0.0");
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
| `Start(code, version)` | se connecte, puis se reconnecte seul après une coupure. `version` est celle de votre programme, sous la forme `1.2.0` : voir [Les versions](#les-versions-070) |
| `Stop()` | annonce le départ, puis coupe la liaison. À appeler aussi avant un redémarrage voulu |
| `IsConnected()` | dit si la carte est reliée en ce moment |
| `Measure(valeurs)` | envoie des nombres |
| `Report(nom, données)` | signale un événement ; les données sont facultatives |
| `SendPhoto(id, heure, nom, données, image, taille)` | envoie un événement et sa photo JPEG, de 256 Ko au plus |
| `OnPhotoAnswered(fonction)` | dit si une photo a été rangée ou refusée |
| `SetState(valeurs)` | annonce l'état des actionneurs et des réglages. N'envoie rien si rien n'a changé |
| `Describe(modèle, nom, fabricant)` | publie le [contrat](#décrire-sa-carte--le-contrat) de la carte |
| `SetCategory(catégorie)` | donne le rôle principal de la carte, pour son [icône](#la-catégorie-060) |
| `SetLanguage(langue)`, `Translate(langue, textes)` | la langue des textes de la carte, et leurs [traductions](#les-langues-080) |
| `OnOrder(nom, description, fonction)` | déclare un ordre et le décrit à Kiwibi |
| `DescribeMeasure(…)`, `DescribeEvent(…)` | décrit une mesure ou un événement qui n'est pas au catalogue |
| `DescribeElementKind(…)`, `OnElementOrder(…)` | décrit une sorte d'[élément](#des-objets-derrière-la-carte--les-éléments-050) (une ampoule) et ses ordres |
| `DescribeElementState(…)`, `SetElementCategory(…)` | décrit un [état](#les-états-dun-élément-0110) que ces objets annoncent, et leur icône |
| `SetElements(liste)` | annonce la liste des éléments et leur état |
| `kiwibi::WatchConnection()` | écoute le Wi-Fi pour savoir pourquoi la carte ne se connecte pas ; avant le Wi-Fi |
| `kiwibi::LastConnectionError()` | la dernière erreur de connexion, à montrer sur la carte |
| `Reply(ordre, résultat)` | répond à un ordre d'élément dont la fonction a rendu `Later()` |

### Les versions (0.7.0)

La carte envoie à Kiwibi deux numéros, montrés sur sa fiche : celui de **votre programme**, donné à `Start`, et celui de **ce composant**, ajouté seul.

Donnez à votre programme une version de la forme `1.2.0` (trois nombres), dans le `CMakeLists.txt` du projet, puis passez-la à `Start` :

```cmake
set(PROJECT_VER "1.2.0")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
```

```cpp
#include "esp_app_desc.h"
kiwibi.Start(code, esp_app_get_description()->version);
```

Sans `PROJECT_VER`, ESP-IDF prend l'identifiant du dernier commit git (`3628ec0-dirty`). Une version d'une autre forme n'est pas refusée : le composant l'écrit dans le journal de la carte, et Kiwibi la montre telle quelle.

### Les noms

Les noms ci-dessous sont ceux du catalogue de Kiwibi, son vocabulaire commun, où chaque grandeur a son unité : elle n'est donc jamais envoyée. Pour tout le reste, la carte [se décrit elle-même](#décrire-sa-carte--le-contrat).

- **Mesures** : `temperature` (°C), `humidity` (%), `pressure` (hPa), `light` (lux), `sound` (dB), `gas_resistance` (Ω), `gas_level` (%), `chip_temperature` (°C), `storage_free` (%), `battery` (%, de 0 à 100), `battery_voltage` (V).
- **Événements** : `motion`, `gas_alarm`, `window_open`, `air_poor`, `moved`, `person`, `snapshot`.
- **Ordres** : `notify`, `drawing`, `switch`, `reboot`, `shutdown`, `ask`, et des réglages comme `volume`, `brightness` ou `alarm`.

Deux capteurs de la même grandeur sur une carte se distinguent par un point : `temperature.outside`. En ajouter au catalogue ne demande pas de modifier ce composant.

Depuis la 0.6.0, `kiwibi/Vocabulary.h` (inclus par `Client.h`) les donne en constantes : `kiwibi::Measure::Temperature`, `kiwibi::Event::Motion`… Une faute de frappe ne compile pas. Un nom ajouté à Kiwibi après cette version s'écrit en toutes lettres.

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

## Décrire sa carte : le contrat

Sans contrat, Kiwibi ne connaît d'une carte que des noms : il faut que leur description soit déjà dans son catalogue. Avec un contrat, **la carte se décrit elle-même**, et Kiwibi construit sa page à partir de cette description : le modèle, les mesures avec leur unité, et pour chaque ordre le bouton, le curseur, la liste ou le formulaire qui convient. Personne n'a rien à ajouter à Kiwibi.

```cpp
// Le modèle. C'est cet appel qui fait publier le contrat.
kiwibi.Describe("desk_lamp", "Lampe de bureau", "Atelier");

// Une mesure et un événement propres à cette carte.
kiwibi.DescribeMeasure({"glow", "Éclat", "lm", 0});          // code, nom, unité, décimales
kiwibi.DescribeEvent({"knocked", "Lampe renversée", true});  // true : montré comme un problème

// Un ordre et sa description : son nom, ses paramètres, son groupe.
kiwibi.OnOrder("glow_level", {"Intensité", {kiwibi::Number("value", 1, 100, "%")}, "Lumière"},
               [](const kiwibi::Fields& data) {
                   lampe.Regler(atoi(data.at("value").c_str()));
                   kiwibi.SetState({{"glow_level", data.at("value")}});   // un réglage : la carte annonce sa valeur
                   return kiwibi::Done();
               });
kiwibi.OnOrder("mood", {"Ambiance", {kiwibi::Choose("value", {{"warm", "Chaude"}, {"cold", "Froide"}})}, "Lumière"}, …);
kiwibi.OnOrder("blink", {"Clignoter", {}, "Lumière", "La lampe va clignoter."}, …);   // sans paramètre : un bouton

kiwibi.Start(code, "1.0.0");
```

Tout se déclare avant `Start`. Le contrat est publié à chaque connexion ; Kiwibi ne le relit que s'il a changé.

### Les paramètres d'un ordre

| Fonction | Ce que Kiwibi affiche | Ce que la carte reçoit |
|---|---|---|
| `Switch(code)` | une bascule | `on` ou `off` |
| `Number(code, min, max, unité)` | un champ borné | un nombre, en texte : `40` |
| `Choose(code, choix)` | des boutons ou une liste, 20 choix au plus | le code du choix |
| `ChooseFrom(code, réglage)` | une liste dont la carte annonce elle-même les choix, un par ligne, dans ce réglage (`SetState`) | le choix |
| `Text(code, longueur)` | un champ de saisie | le texte |
| `Time(code)` | un sélecteur d'heure | `07:30` |
| `Days(code)` | les jours de la semaine | `135` : lundi, mercredi, vendredi |
| `Color(code)` | un rond de couleur et un sélecteur (0.5.0) | `ff8800`, à pleine intensité |
| `Of(sorte, code)` | une sorte plus récente que ce composant. Un Kiwibi qui ne la connaît pas montre un champ de texte | selon la sorte |

Chaque paramètre accepte `.Named("Heure")`, pour un nom différent de celui de l'ordre, `.Optional()`, et `.Confidential()` (voir plus bas).

Un ordre a aussi, dans cet ordre : un **groupe** (les ordres d'un même groupe sont montrés dans une même carte), un **avertissement** à confirmer avant l'envoi, une **durée de validité** en secondes (30 par défaut : une lampe ne doit pas s'allumer une heure après), et le droit d'être **renvoyé** au retour de la carte s'il est resté sans réponse (à ne pas donner à un redémarrage). Sa description, `about`, se remplit à part : `info.about = "…";`.

### Descriptions et données confidentielles (0.4.0)

Kiwibi peut confier les données d'un compte à un service d'IA (son assistant, son bulletin, l'application d'IA que l'utilisateur relie à son compte). Deux champs facultatifs disent à Kiwibi comment traiter celles de votre carte :

```cpp
// « about » : ce qui est mesuré, en une phrase.
kiwibi.DescribeMeasure({"gas", "Gaz", "kΩ", 0, "Résistance du capteur : plus elle est haute, plus l'air est propre."});
// « confidential » : ne va à aucun service d'IA.
kiwibi.DescribeMeasure({"presence_level", "Présence", "%", 0, "", true});
kiwibi.DescribeEvent({"someone", "Quelqu'un", false, "", true});
// Un paramètre d'ordre : sa valeur reste dans Kiwibi.
kiwibi::OrderInfo note{"Message", {kiwibi::Text("text", 80).Confidential()}};
note.about = "Affiche le texte sur l'écran de la carte.";
kiwibi.OnOrder("note", note, …);
```

- **`about`** s'affiche sous la courbe ou sous la commande. **L'assistant de Kiwibi ne la lit qu'après l'accord d'un administrateur du compte**, qui l'a lue d'abord ; si votre programme change le texte, l'accord est à redonner. Une phrase sur une ligne, 120 caractères au plus, sans adresse web, adresse de courrier, balise, accolade ni caractère invisible. Une description qui ne respecte pas ces règles est écartée, sans refuser le reste du contrat ; le composant le signale dans le journal de la carte (`Contrat : description de « gas » ecartee…`).
- **`confidential`** garde la donnée hors des services d'IA : ses valeurs, ses événements, et les alertes qui portent dessus. Un administrateur du compte peut l'ouvrir, appareil par appareil. Elle reste visible dans Kiwibi comme les autres.
- Un Kiwibi plus ancien ignore ces deux champs.

### Des objets derrière la carte : les éléments (0.5.0)

Une passerelle porte d'autres objets derrière elle : des ampoules Zigbee, par exemple. Kiwibi les montre dans une carte à part, une ligne par objet, avec ses commandes sur la ligne. On les appelle des **éléments**.

```cpp
kiwibi.Describe("light_gateway", "Passerelle d'ampoules", "Atelier");

// La sorte d'objet, puis ses ordres. « Ampoules » : le titre de la carte dans Kiwibi.
kiwibi.DescribeElementKind("light", "Ampoule", "Ampoules");
kiwibi::OrderInfo level{"Luminosité", {kiwibi::Number("value", 1, 100, "%")}};
level.lifetimeSeconds = 90;   // sur la radio, une ampoule peut mettre plus d'une minute à répondre
kiwibi.OnElementOrder("light", "brightness", level,
                      [](const std::string& order, const std::string& element, const kiwibi::Fields& data) {
                          zigbee.SetLevel(element, atoi(data.at("value").c_str()), order);   // part sur la radio
                          return kiwibi::Later();   // la réponse viendra plus tard
                      });

// Plus tard, quand l'ampoule a répondu (depuis n'importe quelle tâche) :
kiwibi.Reply(order, kiwibi::Done());                         // ou kiwibi::Refused("ampoule injoignable")

// La liste complète des objets, dans leur état du moment : à chaque changement.
kiwibi.SetElements({{"a4c138963672c25b", "light", "Salon", true, {{"on", "on"}, {"brightness", "80"}, {"white", "2700"}}, std::nullopt}});
```

- **`DescribeElementKind(sorte, nom, groupe)`** et **`OnElementOrder(sorte, code, description, fonction)`** : avant `Start`, après `Describe`. Kiwibi appelle l'ordre `light.brightness` ; la fonction reçoit l'identifiant de l'ordre, celui de l'objet visé, et les paramètres.
- **`Later()`** dit que l'ordre est en route : Kiwibi le montre « Envoyé » jusqu'à la réponse, donnée par **`Reply(ordre, résultat)`** avant la fin de sa validité. Une seule réponse par ordre. `Later()` est réservé aux ordres d'élément.
- **`SetElements(liste)`** : la liste complète. Un objet qui n'y est plus a été retiré. Elle s'appelle depuis n'importe quelle tâche, même avant `Start` ; elle part à la connexion, puis à chaque reconnexion, au plus une fois par seconde, et jamais si elle n'a pas changé. `false` : liste refusée (64 objets et 16 Ko au plus, identifiants uniques).
- **L'identifiant** d'un objet est stable : minuscules, chiffres et `_`, 40 caractères au plus, un chiffre d'abord permis (l'adresse IEEE d'une ampoule convient). Le **nom** peut changer, ou être vide : Kiwibi montre alors la sorte et la fin de l'identifiant, « Ampoule cd12 ».
- **`reachable`** : vide tant que la carte ne le sait pas ; `false` grise la ligne, avec le dernier état connu.
- **L'état** se range par code d'ordre. Pour les ampoules, Kiwibi connaît `on` (`on` ou `off`), `brightness` (1 à 100), `white` (en kelvins) et `color` (`ff8800`, sans intensité) : un seul des deux derniers est en vigueur. Les ordres `name` et `remove` vont dans le menu de la ligne ; donnez à `remove` un avertissement.
- **`Color(code)`** : un paramètre couleur, six chiffres hexadécimaux en minuscules. Kiwibi la ramène à pleine intensité.
- **L'assistant** de Kiwibi lit les noms des objets, mais pas leur état, sauf si un administrateur l'ouvre. Marquez confidentiels le paramètre du nom et l'événement « injoignable ».
- **Les limites** : 8 sortes, 16 ordres par sorte.

### Les états d'un élément (0.11.0)

Un capteur annonce des états que Kiwibi ne peut pas régler : une porte est ouverte, une pile est à 85 %. La carte les décrit, et Kiwibi les affiche **sans connaître ce capteur d'avance**.

```cpp
kiwibi.DescribeElementKind("door", "Porte", "Portes");
kiwibi.SetElementCategory("door", kiwibi::Category::Contact);   // son icône
kiwibi.DescribeElementState("door", {"Porte", kiwibi::Choose("contact", {{"open", "Ouverte"}, {"closed", "Fermée"}})});
kiwibi.DescribeElementState("door", {"Pile", kiwibi::Number("battery", 0, 100, "%")});
kiwibi.DescribeElementState("door", {"Pile à remplacer", kiwibi::Switch("battery_low"), true});   // true : une alerte

// Kiwibi montre « Ouverte · Pile 85 % ».
kiwibi.SetElements({{"24d660fffe000001", "door", "Entrée", true, {{"contact", "open"}, {"battery", "85"}, {"battery_low", "off"}}, std::nullopt}});
```

- **Avant `Start`**, après `DescribeElementKind`. L'ordre des appels est celui de l'affichage.
- **Un choix** s'affiche par son nom seul (« Ouverte ») ; un nombre ou un texte, avec le nom de l'état (« Pile 85 % »).
- **Une alerte** (`Switch` seulement) s'affiche en rouge quand elle vaut `on`, et pas du tout quand elle vaut `off`.
- **Une valeur que la carte ne connaît pas encore** ne s'annonce pas : Kiwibi n'affiche rien pour elle.
- Les limites de `Number` ne servent pas ici. **16 états** par sorte au plus.
- Un Kiwibi plus ancien ignore ces descriptions.

### La catégorie (0.6.0)

Le rôle principal de la carte, pour son icône dans Kiwibi. **Une seule par carte**, même si elle fait plusieurs choses : une montre qui joue la radio reste une montre, et sa radio apparaît dans sa page avec ses commandes.

```cpp
kiwibi.Describe("round", "Montre ronde");
kiwibi.SetCategory(kiwibi::Category::Watch);
```

| Code | Constante | Pour |
|---|---|---|
| `sensor` | `Category::Sensor` | capteur : température, humidité, air… |
| `motion` | `Category::Motion` | détecteur de présence |
| `contact` | `Category::Contact` | ouverture d'une porte, d'une fenêtre |
| `camera` | `Category::Camera` | caméra |
| `light` | `Category::Light` | lampe, ampoule |
| `plug` | `Category::Plug` | prise commandée |
| `switch` | `Category::Switch` | interrupteur, relais |
| `climate` | `Category::Climate` | chauffage, climatisation, ventilation |
| `meter` | `Category::Meter` | compteur d'électricité, d'eau |
| `display` | `Category::Display` | écran |
| `watch` | `Category::Watch` | montre, horloge |
| `radio` | `Category::Radio` | radio |
| `speaker` | `Category::Speaker` | enceinte, sonnette |
| `gateway` | `Category::Gateway` | passerelle vers d'autres objets |
| `other` | `Category::Other` | autre |

- **Facultative** : sans elle, Kiwibi devine d'après les mesures, les événements et les ordres. Un administrateur peut aussi la choisir dans Kiwibi ; celle de la carte l'emporte.
- **Une catégorie inconnue** n'empêche rien : Kiwibi l'ignore et accepte le contrat. Le composant la signale dans le journal de la carte (`ContractWarnings`).
- Un Kiwibi qui ne connaît pas encore les catégories ignore ce champ.

### Les langues (0.8.0)

Chaque personne voit Kiwibi dans sa langue (français ou anglais). Les textes de la carte aussi, si elle les traduit : noms, paramètres, choix, avertissements, groupes, sortes d'éléments et descriptions.

```cpp
namespace Key = kiwibi::Key;
kiwibi.SetLanguage("fr");   // la langue des textes écrits plus haut ; le français si on ne dit rien
kiwibi.Translate("en", {{Key::Name(), "Desk lamp"},
                        {Key::Signal("glow"), "Glow"},
                        {Key::About("glow"), "Light given out, measured by the lamp's sensor."},
                        {Key::Group("Lumière"), "Light"},
                        {Key::Order("mood"), "Mood"},
                        {Key::Choice("mood", "value", "warm"), "Warm"}});
```

| Clé | Le texte |
|---|---|
| `Key::Name()` | le nom du modèle (`Describe`) |
| `Key::Signal(code)`, `Key::About(code)` | le nom d'une mesure ou d'un événement, sa description |
| `Key::Order(code)`, `Key::OrderAbout(code)`, `Key::Warning(code)` | le nom d'un ordre, sa description, son avertissement |
| `Key::Parameter(ordre, paramètre)`, `Key::Choice(ordre, paramètre, choix)` | le nom d'un paramètre, d'un choix |
| `Key::Group(nom)` | un groupe d'ordres, d'après son nom dans la langue de la carte |
| `Key::Kind(sorte)`, `Key::Order("light.on")` | une sorte d'éléments, l'un de ses ordres |
| `Key::State(sorte, état)`, `Key::StateChoice(sorte, état, choix)` | un état de cette sorte, l'un de ses choix |

- **Facultatif** : ce qui n'est pas traduit reste dans la langue de la carte.
- **Le vocabulaire commun est déjà traduit** par Kiwibi : `temperature`, `reboot`… n'ont rien à traduire.
- Une clé qui ne désigne aucun texte, ou une traduction dans la langue de la carte, est laissée de côté sans refuser le contrat ; le composant le signale dans le journal (`ContractWarnings`).
- Une description traduite suit la même règle que les autres (120 caractères, sans adresse ni balise). Si l'une d'elles change, l'accord donné à l'assistant tombe, comme pour la description d'origine.
- Les traductions comptent dans les 16 Ko du contrat.
- Un Kiwibi plus ancien ignore ces deux champs.

### Les règles

- **Les codes** : minuscules sans accent, chiffres et `_`, une lettre d'abord, 40 caractères au plus. Ils ne valent que pour votre carte : deux développeurs peuvent choisir le même sans se gêner.
- **Le vocabulaire commun reste commun.** `temperature`, `humidity`, `motion`… gardent partout le même sens et la même unité : inutile de les décrire, et une description différente est ignorée. Un ordre déclaré sans description (`OnOrder(nom, fonction)`) renvoie lui aussi à ce vocabulaire.
- **Les limites** : 16 Ko pour le contrat, 64 mesures et événements, 64 ordres, 10 paramètres par ordre, noms de 60 caractères sur une ligne, unité de 12 caractères.
- **Un contrat incorrect est refusé en entier**, et Kiwibi garde le précédent. Vérifiez donc les codes et les limites. Au-delà de 16 Ko, le composant ne l'envoie pas et l'écrit dans le journal de la carte.
- **Un programme sans `Describe`** ne publie pas de contrat : Kiwibi oublie alors celui d'un programme précédent.
- Les noms sont affichés tels quels, dans la langue de la carte, sauf s'ils sont [traduits](#les-langues-080).

### Dans un autre langage

Le contrat n'est qu'un message de plus : tout programme qui parle MQTT et sait chiffrer en AES-256-GCM peut se relier à Kiwibi, d'après le [format des messages](#format-des-messages). Chaque dossier ci-dessous contient un petit client et la même lampe qui se décrit.

| Dossier | Pour | Dépendances | Essayé |
|---|---|---|---|
| [`examples/python`](examples/python) | un ordinateur, un Raspberry Pi. Aussi `gateway.py` : une passerelle et deux fausses ampoules, pour les éléments (0.5.0) | `paho-mqtt`, `cryptography` | contre un serveur Kiwibi, sur PC |
| [`examples/dotnet`](examples/dotnet) | .NET 10 : ordinateur, Raspberry Pi, service | `MQTTnet` | contre un serveur Kiwibi, sur PC |
| [`examples/micropython`](examples/micropython) | une carte sous MicroPython (essayé avec la version 1.29) | aucune : un seul fichier | contre un serveur Kiwibi, avec MicroPython pour PC ; pas sur une carte |

```sh
# Python
pip install paho-mqtt cryptography
KIWIBI_CODE="mqtts://…" python lamp.py

# .NET
KIWIBI_CODE="mqtts://…" dotnet run
```

Dans ces clients, la catégorie est un argument de `describe` : `describe("desk_lamp", "Lampe de bureau", category=kiwibi.Category.LIGHT)` ; en .NET, `Describe(…, category: Category.Light)`. Les mêmes constantes existent pour les mesures et les événements (`kiwibi.Measure.TEMPERATURE`, `Measure.Temperature`). `about` et `confidential` sont des arguments nommés : `describe_measure("glow", "Éclat", about="…", confidential=True)`, `number("value", 1, 9, confidential=True)` ; en .NET, `DescribeMeasure(…, about: "…", confidential: true)`, `Parameter.Number(…) with { Confidential = true }` et `new OrderInfo(…) { About = "…" }`. La langue est elle aussi un argument de `describe` (`language="en"`) ; les traductions passent par `translate("en", {kiwibi.Key.signal("glow"): "Glow"})`, en .NET `Translate("en", new Dictionary<string, string> { [Key.Signal("glow")] = "Glow" })`. Au-delà de 16 Ko, ils n'envoient pas le contrat et l'écrivent sur la sortie.

Sous MicroPython, copiez `kiwibi.py` et `lamp.py` sur la carte, puis remplissez le Wi-Fi et le code de connexion en tête de `lamp.py`. Trois différences avec les autres clients :

- **`device.check()` s'appelle souvent**, dans la boucle du programme : c'est lui qui lit les ordres, se reconnecte et renvoie ce qui attend.
- **Le certificat du serveur doit être fourni** (`authority=`, au format DER) quand le code de connexion n'en contient pas : MicroPython ne connaît aucune autorité. Sans lui, le client refuse de se connecter plutôt que de faire confiance à n'importe qui.
- **Le chiffrement est calculé en Python**, MicroPython n'offrant pas AES-GCM : comptez une fraction de seconde par message sur une carte, et environ 3 Ko de mémoire.

### La santé de la carte (0.9.0)

Rien à écrire : le composant s'en charge, pour que Kiwibi dise si une carte plante ou si son Wi-Fi est faible (page « État du parc »).

- **À chaque démarrage**, l'événement `restarted` (`Event::Restarted`), avec la raison dans `reason` : `power_on` (mise sous tension), `software` (redémarrage voulu), `crash` (plantage), `watchdog` (programme bloqué), `brownout` (tension trop basse), `sleep` (réveil d'un sommeil profond), `button` (bouton de remise à zéro), `unknown`. Il est gardé comme tout événement et part à la première connexion.
- **Dans l'état** (`health`), à la connexion puis toutes les 5 minutes : le signal Wi-Fi en dBm (`wifi`, absent sans Wi-Fi), les secondes depuis le démarrage (`uptime`) et la mémoire libre la plus basse depuis le démarrage, en octets (`lowest_heap`).
- Les exemples Python, .NET et MicroPython n'envoient ni l'un ni l'autre : ces champs sont facultatifs. Un Kiwibi plus ancien les ignore.

### Le matériel (0.11.0)

Rien à écrire non plus. Dans l'état, `hardware` donne la puce et sa révision, le nombre de cœurs, la taille de la flash en Mo, la version d'ESP-IDF et le jour de la compilation : `{"chip":"ESP32-C6","revision":"0.2","cores":1,"flash_mb":8,"idf":"v6.1.1","built":"2026-12-28"}`. La marque de la carte n'y est pas : la puce ne la connaît pas.

Un élément peut aussi porter la marque et le modèle que l'objet donne de lui-même, comme un capteur Zigbee : `element.maker = "SONOFF"; element.model = "SNZB-04P";`. Laissez-les vides si l'objet ne les donne pas.

Seule l'administration de Kiwibi montre ces informations.

### Pourquoi la carte n'a pas pu se connecter (0.10.0)

Quand une carte ne joint pas Kiwibi, Kiwibi ne peut pas savoir pourquoi : elle ne lui parle pas. Le composant garde donc la dernière erreur de connexion et l'envoie à la liaison réussie suivante, une seule fois, dans `health.last_error` : `{"code":"wifi_password","count":37,"at":1798224291}` (`at` : secondes Unix, absent si la carte ne connaissait pas l'heure).

| Code | Ce qui s'est passé |
|---|---|
| `wifi_not_found` | réseau Wi-Fi introuvable (nom, bande 2,4 GHz, distance) |
| `wifi_password` | mot de passe Wi-Fi refusé |
| `no_ip` | reliée au Wi-Fi, mais aucune adresse IP reçue en 30 s |
| `dns` | nom du serveur introuvable |
| `tls` | liaison chiffrée refusée (certificat, heure de la carte) |
| `mqtt_refused` | Kiwibi refuse la clé (carte déliée, nouvelle clé créée) |
| `mqtt_unreachable` | serveur injoignable |

```cpp
nvs_flash_init();
esp_event_loop_create_default();
kiwibi::WatchConnection();   // avant le Wi-Fi : sinon ses erreurs du démarrage ne sont pas vues
// … connecter le Wi-Fi, puis kiwibi.Start(…) …

// Sur la page web ou l'écran de la carte, quand Kiwibi n'est pas joignable :
if (const auto last = kiwibi::LastConnectionError())
{
    printf("%s, %u fois\n", kiwibi::CodeOf(last->error), static_cast<unsigned>(last->count));
}
```

- `Start` appelle aussi `WatchConnection` : sans l'appel avant le Wi-Fi, seules les erreurs qui suivent `Start` sont vues.
- L'erreur est gardée en mémoire permanente (espace `kiwibi` de NVS), même après un redémarrage : écrite à la 1re, 2e, 4e, 8e… répétition, pour ne pas user la mémoire flash. Sans `nvs_flash_init()`, elle reste en mémoire vive.
- Pendant que la carte n'a pas d'adresse IP, les échecs vers le serveur ne sont pas notés : la cause est déjà le Wi-Fi.
- Python, .NET et MicroPython remplissent le même champ avec ce qu'ils savent (`dns`, `tls`, `mqtt_refused`, `mqtt_unreachable`), en mémoire seulement : `last_error` (Python, MicroPython) ou `LastError` (.NET).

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
| `kiwibi/v1/<carte>/status` | carte → serveur, gardé | `{"online":true,"version":"1.0.0","sdk":"0.11.1","capabilities":["switch"],"state":{"switch":"on"},"health":{"wifi":-61,"uptime":3600,"lowest_heap":51200}}` ; `health` est facultatif |
| `kiwibi/v1/<carte>/contract` | carte → serveur, gardé | le contrat, voir ci-dessous. `status` porte alors `"contract":1` |
| `kiwibi/v1/<carte>/elements` | carte → serveur, gardé | `[{"id":"a4c1…","kind":"light","name":"Salon","reachable":true,"state":{"on":"on"}}]` ; un ordre d'élément arrive comme `{"type":"light.on","data":{"element":"a4c1…","value":"on"}}` |
| `kiwibi/v1/<carte>/telemetry` | carte → serveur | `{"id":"…","at":"2026-12-17T08:30:00Z","values":{"temperature":21.4}}` |
| `kiwibi/v1/<carte>/events` | carte → serveur | `{"id":"…","at":"…","type":"motion","data":{}}` |
| `kiwibi/v1/<carte>/photos` | carte → serveur | le même JSON qu'un événement, un retour à la ligne, puis l'image JPEG telle quelle |
| `kiwibi/v1/<carte>/acks/<id>` | serveur → carte | `{"status":"stored"}` ou `{"status":"rejected","reason":"…"}` |
| `kiwibi/v1/<carte>/commands/<id>` | serveur → carte | `{"type":"switch","expiresAt":"…","data":{"state":"on"}}` |
| `kiwibi/v1/<carte>/replies/<id>` | carte → serveur | `{"status":"done"}` ou `{"status":"failed","error":"…"}` |

**Code de connexion** : `mqtts://<carte>:<clé>@<adresse>:<port>/<racine>#<certificat>`. La clé a 64 caractères : la première moitié est le mot de passe MQTT ; la seconde, jamais envoyée, sert à chiffrer les messages. Le certificat, en base64, est absent si le serveur a un certificat public ordinaire.

**Chiffrement** : un octet de version (1), 12 octets tirés au hasard, le message chiffré, puis 16 octets de contrôle. La clé AES est l'empreinte SHA-256 de la seconde moitié de la clé. L'adresse MQTT est contrôlée elle aussi : un message recopié vers une autre adresse est refusé.

**Contrat** : ce qui est vide peut être omis ; un simple code dans une liste renvoie au vocabulaire commun.

```json
{ "contract": 1, "model": "desk_lamp", "name": "Lampe de bureau", "maker": "Atelier", "category": "light",
  "measures": [{ "code": "glow", "name": "Éclat", "unit": "lm", "decimals": 0, "about": "Lumière émise par la lampe." },
               { "code": "presence_level", "name": "Présence", "unit": "%", "decimals": 0, "confidential": true }],
  "events":   [{ "code": "knocked", "name": "Lampe renversée", "alert": true }],
  "orders":   [{ "code": "glow_level", "name": "Intensité", "group": "Lumière", "warning": null, "lifetime": 30, "resend": true,
                 "parameters": [{ "code": "value", "kind": "number", "name": "Intensité", "required": true,
                                  "min": 1, "max": 100, "unit": "%", "choices": [], "from": null, "confidential": false }],
                 "about": "Règle la lumière de 1 à 100 %." },
               "reboot"] }
```

`about` (mesure, événement, ordre) et `confidential` (mesure, événement, paramètre) sont décrits plus haut, dans « Descriptions et données confidentielles ».

`kind` : `text`, `number`, `choice` (avec `choices` : `[{"code":"warm","name":"Chaude"}]`), `switch`, `time`, `days`. Une sorte inconnue est traitée comme un texte.

Un ordre de plus de 4 Ko environ n'est pas lu.

## Essais sur PC

Le format des messages et le chiffrement s'essaient sans carte, sous Linux ou WSL, avec `gcc` et `g++` :

```sh
kiwibi/host_test/run.sh <dossier de cJSON.c> <dossier d'ESP-IDF>
```

`cJSON.c` se trouve dans `managed_components` d'un projet déjà compilé, par exemple `examples/basic`.

## Licence

[MIT](LICENSE)
