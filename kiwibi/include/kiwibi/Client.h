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
// Start, Stop, Measure, Report et SendPhoto s'appellent depuis une seule et même tâche. SetState peut
// aussi l'être depuis la fonction d'un ordre ; SetElements et Reply, depuis n'importe quelle tâche.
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
#include <vector>

#include "kiwibi/Contract.h"
#include "kiwibi/Protocol.h"
#include "kiwibi/Vocabulary.h"

namespace kiwibi {

    // Ce que la carte a fait d'un ordre. error : la raison d'un refus, montrée à l'utilisateur.
    struct Result
    {
        bool done = true;
        std::string error;
        bool later = false;
    };
    inline Result Done() { return {}; }
    inline Result Refused(std::string reason) { return {false, std::move(reason)}; }
    // Pour un ordre d'élément seulement : l'ordre est en route (vers une ampoule, par la radio). La
    // carte répondra elle-même, par Client::Reply, avant la fin de sa validité. Kiwibi le montre
    // « Envoyé » jusque-là.
    inline Result Later() { return {true, "", true}; }

    // Exécutée dans la tâche du client MQTT, pas dans la tâche principale : elle doit rendre
    // la main vite, et protéger ce qu'elle partage.
    using OrderHandler = std::function<Result(const Fields& data)>;

    // Un ordre qui vise un objet derrière la carte. order : l'identifiant de l'ordre, à donner à
    // Client::Reply si la fonction a rendu Later(). element : l'identifiant de l'objet visé. data :
    // les paramètres, sans « element ». Exécutée dans la tâche du client MQTT, comme OrderHandler.
    using ElementOrderHandler = std::function<Result(const std::string& order, const std::string& element, const Fields& data)>;

    // La réponse de Kiwibi à une photo. Exécutée elle aussi dans la tâche du client MQTT.
    using PhotoHandler = std::function<void(const std::string& id, bool stored)>;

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

        // --- Le contrat : la carte se décrit elle-même (voir Contract.h). Tout se déclare avant Start. ---

        // Le modèle de la carte. C'est cet appel qui fait publier le contrat : sans lui, les
        // descriptions ci-dessous restent dans la carte, et tout vient du catalogue de Kiwibi.
        void Describe(const std::string& model, const std::string& name, const std::string& maker = "");
        // Le rôle principal de la carte, pour son icône dans Kiwibi : kiwibi::Category::Watch (Vocabulary.h).
        // Une seule, même pour une carte qui fait plusieurs choses. Sans cet appel, Kiwibi la devine.
        void SetCategory(const std::string& category);
        // La langue des textes de la carte : « fr » (par défaut), « en »… Deux lettres minuscules.
        void SetLanguage(const std::string& language);
        // Leurs traductions dans une autre langue (voir Contract.h, kiwibi::Key). Peut être appelée
        // plusieurs fois pour une même langue : les textes s'ajoutent.
        void Translate(const std::string& language, Texts texts);
        // Un ordre avec sa description : Kiwibi n'a pas besoin de le connaître d'avance.
        void OnOrder(const std::string& type, OrderInfo info, OrderHandler handler);
        // Une mesure ou un événement qui n'est pas dans le vocabulaire commun de Kiwibi.
        void DescribeMeasure(MeasureInfo measure);
        void DescribeEvent(EventInfo event);

        // --- Les éléments : des objets derrière la carte, une ampoule par exemple (voir Contract.h). ---

        // Une sorte d'objet, et ses ordres, avec leur description. À déclarer avant Start, après
        // Describe : les sortes font partie du contrat. Sur la radio, une ampoule peut mettre
        // plus d'une minute à répondre : donnez à ses ordres une validité qui le permet (90 s).
        void DescribeElementKind(const std::string& kind, const std::string& name, const std::string& group = "");
        // Un état que ces objets annoncent dans Element::state, et qu'aucun ordre ne règle. Kiwibi le
        // montre avec ce nom, sans rien savoir de l'objet :
        //     DescribeElementState("door", {"Porte", Choose("contact", {{"open", "Ouverte"}, {"closed", "Fermée"}})});
        void DescribeElementState(const std::string& kind, ElementStateInfo info);
        // L'icône de ces objets : kiwibi::Category::Contact (Vocabulary.h).
        void SetElementCategory(const std::string& kind, const std::string& category);
        void OnElementOrder(const std::string& kind, const std::string& code, OrderInfo info, ElementOrderHandler handler);

        // La liste complète des objets, dans leur état du moment. Depuis n'importe quelle tâche, et
        // même avant Start : elle part à la connexion, puis à chaque reconnexion. Rien n'est envoyé
        // si elle n'a pas changé, et au plus une fois par seconde : la dernière liste l'emporte.
        // false : liste refusée (voir WriteElements), rien n'est changé.
        bool SetElements(const std::vector<Element>& elements);

        // La réponse à un ordre pour lequel la fonction a rendu Later(). Depuis n'importe quelle
        // tâche. Une seule réponse par ordre : les suivantes sont ignorées.
        void Reply(const std::string& order, const Result& result);

        // Se connecte, puis se reconnecte seule après chaque coupure. À appeler une fois le
        // Wi-Fi connecté. false : code incorrect. Remplace la liaison en cours.
        bool Start(const std::string& connectionCode, const std::string& version);
        void Stop();
        bool IsConnected() const;

        // Envoie des mesures, ou un événement. Hors ligne, les derniers envois attendent en
        // mémoire ; ils sont renvoyés tant que Kiwibi n'a pas répondu qu'il les a rangés.
        void Measure(const Values& values);
        void Report(const std::string& type, const Fields& data = {});

        // Un événement et son image JPEG (256 Ko au plus). "id" la désigne, et "at" dit quand elle
        // a été prise (secondes depuis 1970, 0 si l'heure est inconnue).
        // Contrairement à Report, la photo n'est PAS gardée en mémoire : c'est à la carte de la
        // garder, et de la renvoyer avec le même id tant que la réponse n'est pas arrivée. Reçue
        // deux fois, elle ne compte qu'une fois. false : elle n'est pas partie.
        bool SendPhoto(const std::string& id, int64_t at, const std::string& type, const Fields& data,
                       const uint8_t* jpeg, size_t size);

        // À déclarer avant Start. Rangée ou refusée, la photo n'a plus à être envoyée.
        void OnPhotoAnswered(PhotoHandler handler);

        // L'état des actionneurs et des réglages, montré dans Kiwibi : SetState({{"switch", "on"}}).
        // La valeur d'un ordre porte son nom, ou « ordre_paramètre » s'il en a plusieurs :
        // « alarm_time ». Rien n'est envoyé si rien n'a changé.
        void SetState(const Fields& values);

    private:
        struct State;
        std::unique_ptr<State> state_;
    };

    // Écoute le Wi-Fi, pour savoir pourquoi la carte ne joint pas Kiwibi (réseau introuvable, mot de
    // passe refusé, pas d'adresse IP). À appeler juste après esp_event_loop_create_default(), avant
    // de connecter le Wi-Fi : sinon, les erreurs du démarrage ne sont pas vues. Start l'appelle aussi.
    // La dernière erreur est gardée en mémoire permanente (nvs_flash_init() d'abord) et part vers
    // Kiwibi à la liaison réussie suivante.
    void WatchConnection();

    // La dernière erreur de connexion depuis la dernière liaison réussie, même après un redémarrage :
    // à montrer sur la page web ou l'écran de la carte quand Kiwibi n'est pas joignable. Aucune une
    // fois la carte reliée. CodeOf(erreur->error) la nomme : « wifi_password »…
    std::optional<LastError> LastConnectionError();

} // namespace kiwibi
