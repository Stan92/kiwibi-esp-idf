// Les règles de Protocol.h, essayées sur PC.
#include <cmath>
#include <cstdio>

#include "kiwibi/Contract.h"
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
    Check(WriteStatus("1.0", {"notify", "switch"}, {{"switch", "on"}}) ==
              R"({"online":true,"version":"1.0","capabilities":["notify","switch"],"state":{"switch":"on"}})", "etat ecrit");

    Check(WriteStatus("1.0", {"blink"}, {}, true) == R"({"online":true,"version":"1.0","capabilities":["blink"],"state":{},"contract":1})",
          "etat d'une carte qui se decrit");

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
    Contract empty;
    empty.model = "bare";
    empty.name = "Nue";
    Check(WriteContract(empty) == R"({"contract":1,"model":"bare","name":"Nue","measures":[],"events":[],"orders":[]})", "contrat sans rien de propre");

    printf(failures == 0 ? "Protocole : tout est bon\n" : "Protocole : %d echec(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
