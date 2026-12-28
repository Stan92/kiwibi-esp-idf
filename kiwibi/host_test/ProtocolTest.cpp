// Les règles de Protocol.h, essayées sur PC.
#include <cmath>
#include <cstdio>

#include "kiwibi/Contract.h"
#include "kiwibi/Vocabulary.h"
#include "kiwibi/Protocol.h"

static int failures = 0;

static void Check(bool ok, const char* what)
{
    if (!ok)
    {
        failures++;
        printf("ECHEC : %s\n", what);
    }
}

int main()
{
    using namespace kiwibi;

    const std::string key = std::string(32, 'p') + std::string(32, 's');

    const std::string certificate(160, 'A');
    const auto full = ReadConnection(" mqtts://abc234:" + key + "@192.168.1.10:8885/kiwibi#" + certificate + "\r\n");
    Check(full && full->address == "mqtts://192.168.1.10:8885" && full->device == "abc234" && full->password == std::string(32, 'p') && full->secret == std::string(32, 's') && full->root == "kiwibi",
          "le code de connexion est lu en entier");
    Check(full && full->certificate == "-----BEGIN CERTIFICATE-----\n" + std::string(64, 'A') + "\n" + std::string(64, 'A') + "\n" +
                                           std::string(32, 'A') + "\n-----END CERTIFICATE-----\n",
          "le certificat est remis en forme");
    const auto open = ReadConnection("mqtts://abc:" + key + "@kiwibi.example:8883/kiwibi");
    Check(open && open->certificate.empty(), "sans certificat : un certificat public est attendu");
    Check(!ReadConnection("mqtt://abc:" + key + "@192.168.1.10:1883/kiwibi"), "une adresse non chiffree est refusee");
    Check(!ReadConnection("mqtts://abc:" + key + "@192.168.1.10:8885/kiwibi#AAAA"), "un certificat coupe est refuse");
    Check(!ReadConnection("mqtts://abc:courte@192.168.1.10:8885/kiwibi"), "une cle coupee est refusee");
    Check(!ReadConnection("mqtts://abc@192.168.1.10:8885/kiwibi"), "une cle absente est refusee");
    Check(!ReadConnection("mqtts://192.168.1.10:8885/kiwibi"), "un code sans acces est refuse");
    Check(!ReadConnection("mqtts://abc:" + key + "@/kiwibi"), "une adresse vide est refusee");
    Check(!ReadConnection("mqtts://abc:" + key + "@hote:1/a/b"), "une racine en deux mots est refusee");
    Check(!ReadConnection("") && !ReadConnection("bonjour") && !ReadConnection("mqtts://"), "un texte quelconque est refuse");

    Check(WriteDate(1797496113) == "2026-12-17T08:28:33Z", "date ecrite");
    Check(ReadDate("2026-12-17T08:28:33Z") == 1797496113, "date lue");
    Check(ReadDate("2026-12-17T08:28:33.1234567+00:00") == 1797496113, "date lue, telle que .NET l'ecrit");
    Check(ReadDate("2028-02-29T00:00:00Z") == 1835395200, "annee bissextile");
    Check(ReadDate("hier") == 0 && ReadDate("2026-12-17T08:28:33+02:00") == 0 && ReadDate("") == 0, "date illisible");

    const auto order = ReadOrder(R"({"type":"notify","expiresAt":"2026-12-17T08:28:33+00:00","data":{"text":"Déjà \"prêt\"","n":3}})");
    Check(order && order->type == "notify" && order->expiresAt == 1797496113 && order->data.size() == 1 &&
              order->data.at("text") == "Déjà \"prêt\"", "ordre lu");
    Check(ReadOrder(R"({"type":"reboot"})").has_value(), "ordre sans donnee ni limite");
    Check(!ReadOrder(R"({"type":"reboot","expiresAt":"demain"})"), "limite illisible : ordre ignore");
    Check(!ReadOrder("[]") && !ReadOrder("{") && !ReadOrder("") && !ReadOrder(R"({"type":3})"), "ordre illisible");

    Check(ReadAck(R"({"status":"stored"})")->stored, "accuse : range");
    Check(ReadAck(R"({"status":"rejected","reason":"x"})")->reason == "x", "accuse : refuse");
    Check(!ReadAck(R"({"status":"?"})"), "accuse inconnu");

    Check(WriteMeasures("m1", 1797496113, {{"temperature", 21.4}, {"humidity", 48}}) ==
              R"({"id":"m1","at":"2026-12-17T08:28:33Z","values":{"humidity":48,"temperature":21.4}})", "mesures ecrites");
    Check(WriteMeasures("m1", 0, {{"temperature", NAN}, {"humidity", 48}}) == R"({"id":"m1","values":{"humidity":48}})",
          "sans heure, et capteur en panne omis");
    Check(WriteMeasures("m1", 0, {{"temperature", NAN}}).empty(), "rien a envoyer");
    Check(WriteReport("e1", 0, "motion", {{"score", "84"}}) == R"({"id":"e1","type":"motion","data":{"score":"84"}})", "evenement ecrit");
    const uint8_t jpeg[] = {0xFF, 0xD8, 0xFF, 0x00, '\n', 0x01};
    Check(WritePhoto("p1", 0, "person", {{"score", "66"}}, jpeg, sizeof(jpeg)) ==
              R"({"id":"p1","type":"person","data":{"score":"66"}})" + std::string("\n\xFF\xD8\xFF\0\n\x01", 7), "photo ecrite");
    Check(WriteReply(false, "file pleine") == R"({"status":"failed","error":"file pleine"})", "refus ecrit");
    Check(WriteReply(true, "") == R"({"status":"done"})", "reponse ecrite");
    Check(WriteStatus("1.0.0", {"notify", "switch"}, {{"switch", "on"}}) ==
              R"({"online":true,"version":"1.0.0","sdk":"0.11.0","capabilities":["notify","switch"],"state":{"switch":"on"}})", "etat ecrit");

    Check(WriteStatus("1.0.0", {"blink"}, {}, true) ==
              R"({"online":true,"version":"1.0.0","sdk":"0.11.0","capabilities":["blink"],"state":{},"contract":1})",
          "etat d'une carte qui se decrit");
    Check(WriteStatus("1.0.0", {}, {}, false, {-61, 3600, 51200, std::nullopt}) ==
              R"({"online":true,"version":"1.0.0","sdk":"0.11.0","capabilities":[],"state":{},"health":{"wifi":-61,"uptime":3600,"lowest_heap":51200}})",
          "etat avec la sante");
    Check(WriteStatus("1.0.0", {}, {}, false, {std::nullopt, 12, std::nullopt, std::nullopt}) ==
              R"({"online":true,"version":"1.0.0","sdk":"0.11.0","capabilities":[],"state":{},"health":{"uptime":12}})",
          "sante sans Wi-Fi");

    Check(WriteStatus("1.0.0", {}, {}, false, {}, {"ESP32-C6", "0.2", 1, 8, "v6.1.1", "2026-12-28"}) ==
              R"({"online":true,"version":"1.0.0","sdk":"0.11.0","capabilities":[],"state":{},)"
              R"("hardware":{"chip":"ESP32-C6","revision":"0.2","cores":1,"flash_mb":8,"idf":"v6.1.1","built":"2026-12-28"}})",
          "etat avec le materiel");
    Check(ChipName("esp32c6") == "ESP32-C6" && ChipName("esp32p4") == "ESP32-P4" && ChipName("esp32") == "ESP32", "nom de la puce");
    Check(BuildDay("Dec 28 2026") == "2026-12-28" && BuildDay("Jan  3 2027") == "2027-01-03", "jour de compilation");
    Check(BuildDay("").empty() && BuildDay("anF 1 2026").empty() && BuildDay("Dec 45 2026").empty(), "jour illisible : rien");

    // La derniere erreur de connexion : envoyee avec la sante, l'heure seulement si la carte la connaissait.
    Health failed;
    failed.lastError = LastError{ConnectionError::WifiPassword, 37, 1798224291};
    Check(WriteStatus("1.0.0", {}, {}, false, failed) ==
              R"({"online":true,"version":"1.0.0","sdk":"0.11.0","capabilities":[],"state":{},"health":{"last_error":{"code":"wifi_password","count":37,"at":1798224291}}})",
          "etat avec la derniere erreur");
    failed.lastError = LastError{ConnectionError::Dns, 1, std::nullopt};
    Check(WriteStatus("1.0.0", {}, {}, false, failed).find(R"("last_error":{"code":"dns","count":1})") != std::string::npos,
          "derniere erreur sans heure");
    for (const char* code : {"wifi_not_found", "wifi_password", "no_ip", "dns", "tls", "mqtt_refused", "mqtt_unreachable"})
    {
        Check(ConnectionErrorOf(code) && std::string(CodeOf(*ConnectionErrorOf(code))) == code, code);
    }
    Check(!ConnectionErrorOf("other"), "code d'erreur inconnu");

    // Une erreur qui se repete est comptee ; une autre sorte repart de 1.
    LastError noted = Note(std::nullopt, ConnectionError::Tls, std::nullopt);
    Check(noted.count == 1 && WorthSaving(noted), "premiere erreur, gardee");
    noted = Note(noted, ConnectionError::Tls, 10);
    Check(noted.count == 2 && noted.at == 10 && WorthSaving(noted), "deuxieme, gardee");
    noted = Note(noted, ConnectionError::Tls, 20);
    Check(noted.count == 3 && !WorthSaving(noted), "troisieme, pas recrite");
    noted = Note(noted, ConnectionError::Tls, 30);
    Check(noted.count == 4 && WorthSaving(noted), "quatrieme, gardee");
    noted = Note(noted, ConnectionError::Dns, std::nullopt);
    Check(noted.count == 1 && noted.error == ConnectionError::Dns && !noted.at, "autre sorte : repart de 1");
    Check(IsVersion("1.0.0") && IsVersion("12.34.567"), "versions bien formees");
    Check(!IsVersion("1.0") && !IsVersion("3628ec0-dirty") && !IsVersion("1.0.0.1") && !IsVersion("1..0") && !IsVersion(".1.0") &&
              !IsVersion("1.0.") && !IsVersion("v1.0.0") && !IsVersion(""),
          "versions mal formees");

    // Le contrat : ce qui est vide n'est pas ecrit, un ordre sans description n'est qu'un code.
    Contract contract;
    contract.model = "desk_lamp";
    contract.name = "Lampe de bureau";
    contract.maker = "Atelier";
    contract.measures.push_back({"glow", "Eclat", "lm", 0});
    contract.events.push_back({"knocked", "Lampe renversee", true});
    contract.orders.emplace_back("glow_level", OrderInfo{"Intensite", {Number("value", 1, 100, "%")}, "Lumiere", "", 0, true});
    contract.orders.emplace_back("mood", OrderInfo{"Ambiance", {Choose("value", {{"warm", "Chaude"}, {"cold", "Froide"}})}});
    contract.orders.emplace_back("alarm", OrderInfo{"Reveil", {Time("time").Named("Heure"), Days("days").Optional(), Switch("enabled"),
                                                             Text("label", 20), ChooseFrom("sound", "sounds"), Of("color", "tint")},
                                                   "", "Le reveil sonnera.", 60});
    contract.orders.emplace_back("reboot", std::nullopt);
    Check(WriteContract(contract) ==
              R"({"contract":1,"model":"desk_lamp","name":"Lampe de bureau","maker":"Atelier",)"
              R"("measures":[{"code":"glow","name":"Eclat","unit":"lm","decimals":0}],)"
              R"("events":[{"code":"knocked","name":"Lampe renversee","alert":true}],)"
              R"("orders":[{"code":"glow_level","name":"Intensite","group":"Lumiere","resend":true,)"
              R"("parameters":[{"code":"value","kind":"number","min":1,"max":100,"unit":"%"}]},)"
              R"({"code":"mood","name":"Ambiance","parameters":[{"code":"value","kind":"choice",)"
              R"("choices":[{"code":"warm","name":"Chaude"},{"code":"cold","name":"Froide"}]}]},)"
              R"({"code":"alarm","name":"Reveil","warning":"Le reveil sonnera.","lifetime":60,"parameters":[)"
              R"({"code":"time","kind":"time","name":"Heure"},{"code":"days","kind":"days","required":false},)"
              R"({"code":"enabled","kind":"switch"},{"code":"label","kind":"text","max":20},)"
              R"({"code":"sound","kind":"text","from":"sounds"},{"code":"tint","kind":"color"}]},)"
              R"("reboot"]})",
          "contrat ecrit");
    // Descriptions et donnees confidentielles : ecrites seulement si elles sont la.
    Contract told;
    told.model = "room";
    told.name = "Piece";
    told.measures.push_back({"warmth", "Chaleur", "C", 1, "Temperature de la puce."});
    told.measures.push_back({"presence_level", "Presence", "%", 0, "", true});
    told.events.push_back({"someone", "Quelqu'un", false, "", true});
    OrderInfo tone{"Tonalite", {Number("value", 1, 9).Confidential()}};
    tone.about = "Aigu ou grave.";
    told.orders.emplace_back("tone", tone);
    const std::string toldText = WriteContract(told);
    Check(toldText ==
              R"({"contract":1,"model":"room","name":"Piece","measures":[{"code":"warmth","name":"Chaleur","unit":"C","decimals":1,)"
              R"("about":"Temperature de la puce."},{"code":"presence_level","name":"Presence","unit":"%","decimals":0,"confidential":true}],)"
              R"("events":[{"code":"someone","name":"Quelqu'un","confidential":true}],)"
              R"("orders":[{"code":"tone","name":"Tonalite","about":"Aigu ou grave.","parameters":[)"
              R"({"code":"value","kind":"number","min":1,"max":9,"confidential":true}]}]})",
          "contrat avec descriptions");
    Check(ContractWarnings(told, toldText).empty(), "rien a signaler");

    // Les traductions : la langue apres la categorie, les textes a la fin ; la derniere traduction d'une cle l'emporte.
    Contract spoken = told;
    spoken.language = "fr";
    spoken.texts.push_back({"en", {{Key::Name(), "Room"}, {Key::Signal("warmth"), "Warmth"}, {Key::About("warmth"), "Chip temperature."},
                                   {Key::Order("tone"), "Tone"}, {Key::OrderAbout("tone"), "High or low."}, {Key::Signal("warmth"), "Heat"}}});
    const std::string spokenText = WriteContract(spoken);
    Check(spokenText.find(R"("name":"Piece","language":"fr","measures")") != std::string::npos, "langue ecrite");
    Check(spokenText.find(R"("texts":{"en":{"name":"Room","about:signal:warmth":"Chip temperature.","order:tone":"Tone",)"
                          R"("about:order:tone":"High or low.","signal:warmth":"Heat"}}})") != std::string::npos,
          "traductions ecrites");
    Check(ContractWarnings(spoken, spokenText).empty(), "traductions : rien a signaler");
    Check(Key::Choice("mood", "value", "warm") == "choice:mood:value:warm" && Key::Parameter("light.color", "value") == "parameter:light.color:value" &&
              Key::Group("Radio") == "group:Radio" && Key::Kind("light") == "kind:light" && Key::Warning("alarm") == "warning:alarm",
          "cles des textes");
    Contract wrong = spoken;
    wrong.language = "EN";
    wrong.texts = {{"en", {{Key::Signal("missing"), "Missing"}, {Key::About("warmth"), "See https://example.com"}}}, {"fr", {{Key::Name(), "Piece"}}}};
    Check(ContractWarnings(wrong, WriteContract(wrong)).size() == 3, "langue mal ecrite, cle inconnue et description ecartee signalees");
    wrong.language = "";
    Check(ContractWarnings(wrong, WriteContract(wrong)).size() == 3, "traductions dans la langue de la carte signalees");

    // La categorie : ecrite apres le fabricant ; une inconnue est signalee, pas refusee.
    Contract watch;
    watch.model = "round";
    watch.name = "Montre";
    watch.category = Category::Watch;
    const std::string watchText = WriteContract(watch);
    Check(watchText == R"({"contract":1,"model":"round","name":"Montre","category":"watch","measures":[],"events":[],"orders":[]})",
          "categorie ecrite");
    Check(ContractWarnings(watch, watchText).empty(), "categorie connue : rien a signaler");
    watch.category = "wach";
    Check(ContractWarnings(watch, WriteContract(watch)).size() == 1, "categorie inconnue signalee");
    Check(IsKnownCategory(Category::Speaker) && IsKnownCategory("radio") && !IsKnownCategory("audio") && !IsKnownCategory(""),
          "liste des categories");

    // La meme regle que le serveur.
    for (const char* good : {"Résistance du capteur de gaz : plus elle est haute, plus l'air est propre.",
                             "De 0 à 1.5 V, env. 3 fois par heure (± 5 %).", "  Espaces autour  "})
    {
        Check(IsGoodAbout(good), good);
    }
    for (const char* bad : {"Ligne\nsuivante", "Sens\u202einverse", "Invisible\u200b", "<b>gras</b>", "Voir https://exemple",
                            "Ecrire a moi@exemple", "Voir exemple.com", "Voir Www.exemple", "  ", "Emoji \U0001F600", "\xC3"})
    {
        Check(!IsGoodAbout(bad), bad);
    }
    Check(IsGoodAbout(std::string(120, 'a')) && !IsGoodAbout(std::string(121, 'a')), "120 caracteres au plus");
    std::string accents;
    for (int i = 0; i < 120; i++)
    {
        accents += "é";
    }
    Check(IsGoodAbout(accents), "120 caracteres, pas 120 octets");

    told.measures[0].about = "Voir exemple.com";
    Check(ContractWarnings(told, std::string(kMaxContractBytes + 1, ' ')).size() == 2, "description ecartee et contrat trop long");

    Contract empty;
    empty.model = "bare";
    empty.name = "Nue";
    Check(WriteContract(empty) == R"({"contract":1,"model":"bare","name":"Nue","measures":[],"events":[],"orders":[]})", "contrat sans rien de propre");

    // Les sortes d'elements, dans le contrat : apres les ordres de la carte, sous « elements ».
    Contract gateway;
    gateway.model = "light_gateway";
    gateway.name = "Passerelle";
    OrderInfo level{"Luminosite", {Number("value", 1, 100, "%")}};
    level.lifetimeSeconds = 90;
    OrderInfo rename{"Nom", {Text("value", 40).Optional().Confidential()}};
    gateway.kinds.push_back({"light", "Ampoule", "Ampoules",
                             {{"brightness", level}, {"color", {"Couleur", {Color("value")}}}, {"name", rename}}, {}, ""});
    const std::string gatewayText = WriteContract(gateway);
    Check(gatewayText ==
              R"({"contract":1,"model":"light_gateway","name":"Passerelle","measures":[],"events":[],"orders":[],)"
              R"("elements":[{"kind":"light","name":"Ampoule","group":"Ampoules","orders":[)"
              R"({"code":"brightness","name":"Luminosite","lifetime":90,"parameters":[{"code":"value","kind":"number","min":1,"max":100,"unit":"%"}]},)"
              R"({"code":"color","name":"Couleur","parameters":[{"code":"value","kind":"color"}]},)"
              R"({"code":"name","name":"Nom","parameters":[{"code":"value","kind":"text","required":false,"max":40,"confidential":true}]}]}]})",
          "contrat avec une sorte d'element");
    Check(ContractWarnings(gateway, gatewayText).empty(), "sorte d'element : rien a signaler");
    gateway.kinds.push_back({"Bad-Kind", "Autre", "", {}, {}, ""});
    Check(ContractWarnings(gateway, gatewayText).size() == 1, "une sorte mal nommee est signalee");

    // Les etats decrits : ce qu'un capteur annonce, sans ordre pour le regler.
    Contract doors;
    doors.model = "door_gateway";
    doors.name = "Portes";
    doors.kinds.push_back({"door", "Porte", "", {},
                           {{"Porte", Choose("contact", {{"open", "Ouverte"}, {"closed", "Fermee"}})},
                            {"Pile", Number("battery", 0, 100, "%")},
                            {"Pile a remplacer", Switch("battery_low"), true}},
                           Category::Contact});
    doors.texts.push_back({"en", {{Key::State("door", "battery"), "Battery"}, {Key::StateChoice("door", "contact", "open"), "Open"}}});
    const std::string doorsText = WriteContract(doors);
    Check(doorsText ==
              R"({"contract":1,"model":"door_gateway","name":"Portes","measures":[],"events":[],"orders":[],)"
              R"("elements":[{"kind":"door","name":"Porte","orders":[],"category":"contact","states":[)"
              R"({"code":"contact","name":"Porte","kind":"choice","choices":[{"code":"open","name":"Ouverte"},{"code":"closed","name":"Fermee"}]},)"
              R"({"code":"battery","name":"Pile","kind":"number","unit":"%"},)"
              R"({"code":"battery_low","name":"Pile a remplacer","kind":"switch","alert":true}]}],)"
              R"("texts":{"en":{"state:door.battery":"Battery","state:door.contact:open":"Open"}}})",
          "contrat avec des etats decrits");
    Check(ContractWarnings(doors, doorsText).empty(), "etats decrits et traduits : rien a signaler");
    doors.kinds[0].states.push_back({"", Text("Bad")});
    Check(ContractWarnings(doors, doorsText).size() == 1, "un etat mal nomme est signale");

    // La liste des elements.
    std::vector<Element> lights{
        {"a4c138963672c25b", "light", "Salon", true, {{"on", "on"}, {"brightness", "80"}, {"white", "2703"}}, std::nullopt},
        {"0017880104abcd12", "light", "", false, {}, std::vector<std::string>{"on", "remove"}},
        {"0017880104abcd13", "light", "", std::nullopt, {}, std::nullopt},
    };
    Check(WriteElements(lights) ==
              R"([{"id":"a4c138963672c25b","kind":"light","name":"Salon","reachable":true,"state":{"brightness":"80","on":"on","white":"2703"}},)"
              R"({"id":"0017880104abcd12","kind":"light","name":"","reachable":false,"orders":["on","remove"]},)"
              R"({"id":"0017880104abcd13","kind":"light","name":""}])",
          "liste des elements ecrite");
    Check(WriteElements({{"24d660fffe000001", "door", "", true, {}, std::nullopt, "SONOFF", "SNZB-04P"}}) ==
              R"([{"id":"24d660fffe000001","kind":"door","name":"","reachable":true,"maker":"SONOFF","model":"SNZB-04P"}])",
          "la marque et le modele d'un capteur");
    Check(WriteElements({}) == "[]", "liste vide : plus aucun element");
    std::string why;
    std::vector<Element> twice{lights[0], lights[0]};
    Check(WriteElements(twice, &why).empty() && why.find("double") != std::string::npos, "un identifiant en double est refuse");
    Check(WriteElements({{"Salon", "light", "", std::nullopt, {}, std::nullopt}}).empty(), "un identifiant en majuscules est refuse");
    Check(WriteElements(std::vector<Element>(kMaxElements + 1, lights[2])).empty(), "65 elements sont refuses");
    Check(IsElementId("0017880104abcd12") && !IsElementId("") && !IsElementId(std::string(41, 'a')), "identifiants");

    // Un ordre d'element : « light.brightness ».
    const auto split = SplitElementOrder("light.brightness");
    Check(split && split->first == "light" && split->second == "brightness", "ordre d'element lu");
    Check(!SplitElementOrder("reboot") && !SplitElementOrder("a.b.c") && !SplitElementOrder(".on"), "un ordre de carte n'en est pas un");

    printf(failures == 0 ? "Protocole : tout est bon\n" : "Protocole : %d echec(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
