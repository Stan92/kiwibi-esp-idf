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
    // capabilities : les ordres que la carte comprend. described : elle publie aussi son contrat ;
    // sans cette marque, Kiwibi oublie celui d'un programme précédent.
    std::string WriteStatus(const std::string& version, const std::vector<std::string>& capabilities, const Fields& state,
                            bool described = false);

    // « 2026-12-17T08:30:00Z » ↔ secondes depuis 1970. 0 si la date est illisible.
    std::string WriteDate(int64_t seconds);
    int64_t ReadDate(const std::string& text);

} // namespace kiwibi
