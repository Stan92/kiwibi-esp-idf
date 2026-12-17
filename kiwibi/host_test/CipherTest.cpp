// Le chiffrement, essayé sur PC. L'exemple est le même que dans tests/Kiwibi.Tests/SealTests.cs : si les deux
// côtés l'ouvrent, la carte et le serveur se comprennent.
#include <cstdio>

#include "kiwibi/Cipher.h"

static int failures = 0;

static void Check(bool ok, const char* what)
{
    if (!ok)
    {
        failures++;
        printf("ECHEC : %s\n", what);
    }
}

static std::string FromHex(const std::string& hex)
{
    std::string bytes;
    for (size_t i = 0; i + 1 < hex.size(); i += 2)
    {
        bytes += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    }
    return bytes;
}

int main()
{
    const std::string topic = "kiwibi/v1/abc/acks/m1";
    const std::string message = R"({"status":"stored"})";
    kiwibi::Cipher cipher;
    Check(cipher.Close(topic, message).empty(), "sans secret, rien n'est ecrit");
    Check(cipher.SetSecret("23456789abcdefghjkmnpqrstuvwxyz2"), "secret accepte");

    Check(cipher.Open(topic, FromHex("01000102030405060708090a0bc5ac218ab1eba2e8281ce6e01452ede60bcc1fb5a4b81bcc23bc4ad10c0ef2ab225ce9")) == message, "l'exemple ecrit par le serveur s'ouvre");
    std::string closed = cipher.Close(topic, message);
    Check(cipher.Open(topic, closed) == message, "aller et retour");
    Check(closed.find("stored") == std::string::npos && closed != cipher.Close(topic, message), "illisible, et different a chaque fois");
    Check(!cipher.Open("kiwibi/v1/abc/acks/m2", closed), "une autre adresse est refusee");
    Check(!cipher.Open(topic, message) && !cipher.Open(topic, ""), "un message en clair est refuse");
    closed.back() ^= 1;
    Check(!cipher.Open(topic, closed), "un message modifie est refuse");

    kiwibi::Cipher other;
    other.SetSecret("autre");
    Check(!other.Open(topic, cipher.Close(topic, message)), "un autre secret est refuse");

    printf(failures == 0 ? "Chiffrement : tout est bon\n" : "Chiffrement : %d echec(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
