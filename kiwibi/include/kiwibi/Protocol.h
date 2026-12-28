// ============================================================================
// Protocol.h — Le format des messages échangés avec Kiwibi
// ============================================================================
// Du calcul pur : ni réseau, ni matériel. Il s'essaie donc sur PC (host_test/).
// ============================================================================
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kiwibi {

    using Values = std::map<std::string, double>;        // des mesures : « temperature » → 21.4
    using Fields = std::map<std::string, std::string>;   // des données en texte : « state » → « on »

    // Ce que contient le « code de connexion » donné par Kiwibi :
    //     mqtts://appareil:clé@adresse:port/racine#certificat
    struct Connection
    {
        std::string address;       // « mqtts://192.168.1.10:8885 »
        std::string device;        // l'identifiant de la carte
        // SECRETS : ne jamais les écrire dans un log. Les deux moitiés de la clé de la carte.
        std::string password;      // ouvre l'accès au serveur MQTT
        std::string secret;        // chiffre les messages ; n'est jamais envoyé
        std::string root;          // le premier mot des adresses MQTT
        std::string certificate;   // au format PEM ; vide : certificat public ordinaire
    };

    // Vide si le code est incorrect. Une adresse non chiffrée (mqtt://) est refusée : la
    // clé de la carte circulerait en clair.
    std::optional<Connection> ReadConnection(const std::string& code);

    // Un ordre reçu : « switch » avec state = on, « notify » avec text = …
    struct Order
    {
        std::string type;
        int64_t expiresAt = 0;   // secondes depuis 1970 ; 0 : sans limite
        Fields data;
    };
    std::optional<Order> ReadOrder(const std::string& json);

    // La réponse de Kiwibi à un envoi. Rangé ou refusé, il n'a plus à être renvoyé.
    struct Ack
    {
        bool stored = false;
        std::string reason;
    };
    std::optional<Ack> ReadAck(const std::string& json);

    // « at » : secondes depuis 1970, ou 0 si la carte n'a pas l'heure. Kiwibi prend alors
    // l'heure de réception.
    std::string WriteMeasures(const std::string& id, int64_t at, const Values& values);
    std::string WriteReport(const std::string& id, int64_t at, const std::string& type, const Fields& data);
    // Un événement et son image, dans un seul message : le JSON, un retour à la ligne, l'image.
    std::string WritePhoto(const std::string& id, int64_t at, const std::string& type, const Fields& data,
                           const uint8_t* jpeg, size_t size);
    std::string WriteReply(bool done, const std::string& error);
    // La version de ce composant, envoyée à Kiwibi avec celle du programme. La même que dans idf_component.yml.
    constexpr const char* kSdkVersion = "0.11.1";

    // Vrai pour une version de la forme « 1.2.0 » : trois nombres séparés par des points.
    bool IsVersion(const std::string& text);

    // capabilities : les ordres que la carte comprend. described : elle publie aussi son contrat ;
    // sans cette marque, Kiwibi oublie celui d'un programme précédent.
    // La santé de la carte, jointe à son état. Ce qui n'est pas su n'est pas envoyé.
    // Pourquoi la carte n'a pas pu joindre Kiwibi. Le code envoyé est celui de CodeOf.
    enum class ConnectionError : uint8_t
    {
        WifiNotFound = 1,   // "wifi_not_found" : réseau Wi-Fi introuvable
        WifiPassword,       // "wifi_password" : mot de passe Wi-Fi refusé
        NoIp,               // "no_ip" : relié au Wi-Fi, mais aucune adresse IP reçue
        Dns,                // "dns" : nom du serveur introuvable
        Tls,                // "tls" : liaison chiffrée refusée (certificat, heure de la carte)
        MqttRefused,        // "mqtt_refused" : Kiwibi refuse la clé
        MqttUnreachable,    // "mqtt_unreachable" : serveur injoignable
    };

    const char* CodeOf(ConnectionError error);
    std::optional<ConnectionError> ConnectionErrorOf(const std::string& code);

    // La dernière erreur de connexion, et combien de fois elle s'est répétée depuis la dernière liaison réussie.
    struct LastError
    {
        ConnectionError error = ConnectionError::MqttUnreachable;
        uint32_t count = 0;
        std::optional<int64_t> at;   // la dernière fois, en secondes Unix, si la carte connaissait l'heure
    };

    // Une erreur de plus. Une autre sorte d'erreur repart de 1.
    LastError Note(const std::optional<LastError>& last, ConnectionError error, std::optional<int64_t> at);

    // Faut-il la récrire en mémoire permanente : la mémoire flash s'use. Oui à la première, puis à
    // 2, 4, 8, 16… répétitions : une carte qui réessaie toutes les 10 secondes pendant une semaine
    // l'écrit seize fois.
    bool WorthSaving(const LastError& error);

    struct Health
    {
        std::optional<int> wifi;            // signal Wi-Fi, en dBm
        std::optional<int64_t> uptime;      // secondes depuis le démarrage
        std::optional<int64_t> lowestHeap;  // mémoire libre la plus basse depuis le démarrage, en octets
        std::optional<LastError> lastError; // envoyée une fois, à la première liaison réussie qui la suit
    };

    // La puce et ce qui a servi à compiler le programme (0.11.0), lus par le composant. La marque de la
    // carte n'y est pas : la puce ne la connaît pas. Un champ vide, ou à 0, n'est pas envoyé.
    struct Hardware
    {
        std::string chip;       // « ESP32-C6 »
        std::string revision;   // « 0.2 »
        int cores = 0;
        int flashMb = 0;
        std::string idf;        // la version d'ESP-IDF, « v6.1.1 »
        std::string built;      // le jour de la compilation, « 2026-12-28 »
    };

    std::string ChipName(const std::string& target);      // « esp32c6 » → « ESP32-C6 »
    std::string BuildDay(const std::string& compiled);    // « Dec 28 2026 » (__DATE__) → « 2026-12-28 » ; vide si illisible

    std::string WriteStatus(const std::string& version, const std::vector<std::string>& capabilities, const Fields& state,
                            bool described = false, const Health& health = {}, const Hardware& hardware = {});

    // Un objet derrière la carte (une ampoule), tel qu'elle l'annonce à Kiwibi.
    struct Element
    {
        std::string id;     // stable : minuscules, chiffres et « _ », 40 au plus. L'adresse IEEE d'une ampoule convient.
        std::string kind;   // sa sorte, déclarée par DescribeElementKind : « light »
        std::string name;   // vide : Kiwibi montre la sorte et la fin de l'identifiant
        std::optional<bool> reachable;   // vide : pas encore su
        Fields state;       // les réglages en vigueur, par code d'ordre (« brightness » → « 80 »), et les états décrits (« contact » → « open »)
        std::optional<std::vector<std::string>> orders;   // les ordres qu'il comprend ; vide : tous ceux de sa sorte
        std::string maker{};   // facultatif : la marque et le modèle que l'objet donne de lui-même (« SONOFF »,
        std::string model{};   // « SNZB-04P »). Pour l'administration de Kiwibi seulement. 60 caractères au plus.

        bool operator==(const Element&) const = default;
    };

    constexpr size_t kMaxElements = 64;
    constexpr size_t kMaxElementsBytes = 16 * 1024;
    bool IsElementId(const std::string& id);
    // La liste complète : un objet qui n'y est plus a été retiré. Vide si elle serait refusée
    // (plus de 64 objets, identifiant invalide ou en double, plus de 16 Ko) ; problem dit pourquoi.
    std::string WriteElements(const std::vector<Element>& elements, std::string* problem = nullptr);

    // « light.brightness » : l'ordre « brightness » d'un objet de la sorte « light ». Vide si
    // l'ordre vise la carte elle-même.
    std::optional<std::pair<std::string, std::string>> SplitElementOrder(const std::string& type);
    // Dans les données d'un ordre d'élément : l'identifiant de l'objet visé.
    constexpr const char* kElementKey = "element";

    // « 2026-12-17T08:30:00Z » ↔ secondes depuis 1970. 0 si la date est illisible.
    std::string WriteDate(int64_t seconds);
    int64_t ReadDate(const std::string& text);

} // namespace kiwibi
