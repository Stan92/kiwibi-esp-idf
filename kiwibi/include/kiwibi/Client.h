// ============================================================================
// Client.h — La liaison entre une carte et Kiwibi
// ============================================================================
// La même pour toute carte, quels que soient ses capteurs et ses actionneurs :
//
//     kiwibi::Client kiwibi;
//     kiwibi.OnOrder("switch", [](const kiwibi::Fields& data) {      // un actionneur
//         relais.Set(data.at("state") == "on");
//         return kiwibi::Done();
//     });
//     kiwibi.Start(codeDeConnexion, "1.0");
//     kiwibi.Measure({{"temperature", 21.4}, {"humidity", 48}});     // des capteurs
//     kiwibi.Report("motion", {{"score", "84"}});                    // un événement
//
// Les noms (« temperature », « switch »…) sont ceux du catalogue de Kiwibi. En ajouter un
// ne demande pas de modifier ce composant.
//
// Start, Stop, Measure et Report s'appellent depuis une seule et même tâche. SetState peut
// aussi l'être depuis la fonction d'un ordre.
//
// Chaque message est chiffré avec le secret de la carte, dans une liaison elle-même
// chiffrée : il n'est lisible ni sur le réseau, ni par une passerelle.
//
// En direct ou par une passerelle, c'est le même protocole : seul le code change.
// ============================================================================
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "kiwibi/Protocol.h"

namespace kiwibi {

    // Ce que la carte a fait d'un ordre. error : la raison d'un refus, montrée à l'utilisateur.
    struct Result
    {
        bool done = true;
        std::string error;
    };
    inline Result Done() { return {}; }
    inline Result Refused(std::string reason) { return {false, std::move(reason)}; }

    // Exécutée dans la tâche du client MQTT, pas dans la tâche principale : elle doit rendre
    // la main vite, et protéger ce qu'elle partage.
    using OrderHandler = std::function<Result(const Fields& data)>;

    class Client
    {
    public:
        Client();
        ~Client();
        Client(const Client&) = delete;
        Client& operator=(const Client&) = delete;

        // Un ordre que la carte sait exécuter. À déclarer avant Start : la liste est
        // annoncée à Kiwibi, qui ne propose que ces ordres-là, dans le même ordre.
        void OnOrder(const std::string& type, OrderHandler handler);

        // Se connecte, puis se reconnecte seule après chaque coupure. À appeler une fois le
        // Wi-Fi connecté. false : code incorrect. Remplace la liaison en cours.
        bool Start(const std::string& connectionCode, const std::string& version);
        void Stop();
        bool IsConnected() const;

        // Envoie des mesures, ou un événement. Hors ligne, les derniers envois attendent en
        // mémoire ; ils sont renvoyés tant que Kiwibi n'a pas répondu qu'il les a rangés.
        void Measure(const Values& values);
        void Report(const std::string& type, const Fields& data = {});

        // L'état des actionneurs et des réglages, montré dans Kiwibi : SetState({{"switch", "on"}}).
        // La valeur d'un ordre porte son nom, ou « ordre_paramètre » s'il en a plusieurs :
        // « alarm_time ». Rien n'est envoyé si rien n'a changé.
        void SetState(const Fields& values);

    private:
        struct State;
        std::unique_ptr<State> state_;
    };

} // namespace kiwibi
