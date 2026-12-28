// ============================================================================
// Contract.h — Ce que la carte annonce d'elle-même à Kiwibi
// ============================================================================
// Sans contrat, Kiwibi ne connaît d'une carte que des codes (« volume ») : leur nom,
// leurs limites et leur unité doivent déjà être dans son catalogue.
//
// Avec un contrat, la carte les décrit elle-même. Kiwibi construit alors sa page à
// partir de cette description, sans que personne n'ait à le modifier :
//
//     kiwibi.Describe("desk_lamp", "Lampe de bureau", "Atelier");
//     kiwibi.DescribeMeasure({"glow", "Éclat", "lm", 0, "Lumière émise, mesurée par le capteur de la lampe."});
//     kiwibi.OnOrder("glow_level", {"Intensité", {kiwibi::Number("value", 1, 100, "%")}, "Lumière"},
//                    [](const kiwibi::Fields& data) { … });
//
// « about » est une phrase pour l'écran et pour l'assistant de Kiwibi : 120 caractères au plus, sur une
// ligne, sans adresse web ni balise. L'assistant ne la lit qu'après l'accord d'un administrateur du compte.
// « confidential » garde une donnée hors des services d'IA (assistant, bulletin, applications reliées),
// sauf si un administrateur l'ouvre.
//
// Les textes s'écrivent dans une langue (SetLanguage, le français par défaut) et peuvent être
// traduits dans les autres langues de Kiwibi (Translate) : chaque personne les voit dans la sienne.
// Une clé de kiwibi::Key désigne chaque texte ; ce qui n'est pas traduit reste dans la langue de la carte.
//
//     kiwibi.Translate("en", {{kiwibi::Key::Signal("glow"), "Glow"},
//                             {kiwibi::Key::About("glow"), "Light given out, measured by the lamp's sensor."}});
//
// Ce qui appartient au vocabulaire commun de Kiwibi (« temperature », « reboot »…) n'a pas
// à être décrit : son sens est le même pour toutes les cartes.
//
// Du calcul pur : ni réseau, ni matériel. Il s'essaie donc sur PC (host_test/).
// ============================================================================
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kiwibi {

    struct Choice
    {
        std::string code;   // la valeur reçue par la carte
        std::string name;   // ce que Kiwibi affiche
    };

    // Une donnée à fournir avec un ordre. Se crée avec les fonctions ci-dessous.
    struct Parameter
    {
        std::string code;
        std::string kind;   // « text », « number », « choice », « switch », « time », « days »…
        std::string name;   // vide : le nom de l'ordre
        bool required = true;
        std::optional<double> min;
        std::optional<double> max;   // pour un texte : sa longueur
        std::string unit;
        std::vector<Choice> choices;
        std::string from;   // le réglage où la carte annonce elle-même les choix, un par ligne
        bool confidential = false;   // la valeur envoyée ne va à aucun service d'IA

        Parameter& Named(std::string value) { name = std::move(value); return *this; }
        Parameter& Optional() { required = false; return *this; }
        Parameter& Confidential() { confidential = true; return *this; }
    };

    // maxLength 0 : la limite de Kiwibi.
    Parameter Text(std::string code, int maxLength = 0);
    Parameter Number(std::string code, double min, double max, std::string unit = "");
    // « on » ou « off ».
    Parameter Switch(std::string code);
    // 20 choix au plus.
    Parameter Choose(std::string code, std::vector<Choice> choices);
    // Les choix sont ceux que la carte annonce dans un réglage (SetState), un par ligne.
    Parameter ChooseFrom(std::string code, std::string setting);
    // « 07:30 ».
    Parameter Time(std::string code);
    // « 12345 » : du lundi (1) au vendredi (5).
    Parameter Days(std::string code);
    // Une couleur : six chiffres hexadécimaux en minuscules, sans « # » (« ff8800 »). Kiwibi la
    // propose sans intensité : c'est un autre ordre, la luminosité, qui la règle.
    Parameter Color(std::string code);
    // Une sorte que ce composant ne connaît pas encore par son nom. Un Kiwibi qui ne la connaît
    // pas non plus la montre comme un simple texte.
    Parameter Of(std::string kind, std::string code);

    struct OrderInfo
    {
        std::string name{};
        std::vector<Parameter> parameters{};
        std::string group{};         // « Radio » : les ordres d'un même groupe sont montrés ensemble
        std::string warning{};       // à confirmer avant l'envoi : ce qui va se passer
        int lifetimeSeconds = 0;   // 0 : celle de Kiwibi (30 s). Une lampe ne doit pas s'allumer une heure après.
        bool resend = false;       // resté sans réponse, peut-il être renvoyé au retour de la carte ?
        std::string about{};       // ce que fait l'ordre, en une phrase
    };

    struct MeasureInfo
    {
        std::string code{};
        std::string name{};
        std::string unit{};
        int decimals = 1;
        std::string about{};          // ce qui est mesuré, en une phrase
        bool confidential = false;    // les valeurs ne vont à aucun service d'IA
    };

    struct EventInfo
    {
        std::string code{};
        std::string name{};
        bool alert = false;   // à montrer comme un problème
        std::string about{};
        bool confidential = false;
    };

    // Un état que les objets d'une sorte annoncent, sans que Kiwibi puisse le régler : la porte est
    // ouverte, la pile est à 85 %. « value » en dit le code (celui de Element::state), le genre,
    // l'unité et les choix ; se crée avec Choose, Number, Switch ou Text, comme pour un ordre.
    struct ElementStateInfo
    {
        std::string name{};    // « Pile ». Pour un choix, Kiwibi montre seulement le nom du choix.
        Parameter value{};
        bool alert = false;    // pour un Switch : « on » est un problème. Kiwibi le montre en rouge, et tait « off ».
    };

    // Une sorte d'objet que la carte porte derrière elle : les ampoules d'une passerelle Zigbee.
    // Ses ordres visent un objet à la fois ; Kiwibi les montre dans une carte à part, une ligne par
    // objet (voir Client::SetElements). Les codes d'ordre du vocabulaire des ampoules (« on »,
    // « brightness », « white », « color », « name », « remove ») ont leur commande sur la ligne.
    struct ElementKindInfo
    {
        std::string kind{};    // minuscules, chiffres et « _ » : « light »
        std::string name{};    // « Ampoule »
        std::string group{};   // le titre de la carte dans Kiwibi ; vide : le nom
        std::vector<std::pair<std::string, OrderInfo>> orders{};
        std::vector<ElementStateInfo> states{};   // dans l'ordre d'affichage
        std::string category{};   // son icône : kiwibi::Category::… (Vocabulary.h) ; vide : Kiwibi choisit
    };

    // Les textes d'une langue : une clé (kiwibi::Key) et sa traduction.
    using Texts = std::vector<std::pair<std::string, std::string>>;

    // Les clés des textes à traduire. Kiwibi laisse de côté une clé qui ne désigne aucun texte.
    namespace Key {
        std::string Name();                                  // le nom du modèle (Describe)
        std::string Signal(const std::string& code);         // le nom d'une mesure ou d'un événement
        std::string About(const std::string& code);          // sa description
        std::string Order(const std::string& code);          // le nom d'un ordre ; « light.on » pour celui d'une sorte d'éléments
        std::string OrderAbout(const std::string& code);     // sa description
        std::string Warning(const std::string& order);       // son avertissement
        std::string Parameter(const std::string& order, const std::string& parameter);
        std::string Choice(const std::string& order, const std::string& parameter, const std::string& choice);
        std::string Group(const std::string& name);          // un groupe d'ordres, d'après son nom : « Radio »
        std::string Kind(const std::string& kind);           // le nom d'une sorte d'éléments
        std::string State(const std::string& kind, const std::string& code);   // un état de cette sorte
        std::string StateChoice(const std::string& kind, const std::string& code, const std::string& choice);
    } // namespace Key

    struct Contract
    {
        std::string model;   // minuscules, chiffres et « _ » : « desk_lamp »
        std::string name;
        std::string maker;
        std::string category;   // le rôle principal, pour l'icône : kiwibi::Category::… (Vocabulary.h) ; vide : Kiwibi devine
        std::vector<MeasureInfo> measures;
        std::vector<EventInfo> events;
        // Dans l'ordre d'annonce. Sans description : un ordre du vocabulaire commun.
        std::vector<std::pair<std::string, std::optional<OrderInfo>>> orders;
        std::vector<ElementKindInfo> kinds;
        std::string language;   // la langue des textes ci-dessus : « fr », « en »… ; vide : le français
        std::vector<std::pair<std::string, Texts>> texts;   // par langue, leurs traductions
    };

    // Limites de Kiwibi : 16 Ko, 64 mesures et événements, 64 ordres, 10 paramètres par ordre,
    // noms de 60 caractères. Un contrat qui les dépasse est refusé en entier.
    constexpr size_t kMaxContractBytes = 16 * 1024;
    constexpr size_t kMaxAbout = 120;
    constexpr size_t kMaxKinds = 8;          // sortes d'éléments
    constexpr size_t kMaxKindOrders = 16;    // ordres par sorte
    constexpr size_t kMaxKindStates = 16;    // états décrits par sorte
    std::string WriteContract(const Contract& contract);

    // Vrai si Kiwibi gardera cette description. Sinon, il l'écarte sans refuser le contrat.
    bool IsGoodAbout(const std::string& text);

    // Ce que Kiwibi écartera ou refusera : une ligne par problème, vide si tout va bien.
    std::vector<std::string> ContractWarnings(const Contract& contract, const std::string& written);

} // namespace kiwibi
