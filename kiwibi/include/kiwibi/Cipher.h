// ============================================================================
// Cipher.h — Le chiffrement des messages, de la carte jusqu'à Kiwibi
// ============================================================================
// Il s'ajoute à celui de la liaison (TLS) : le serveur MQTT et une passerelle transportent
// les messages sans pouvoir les lire ni les modifier. AES-256-GCM, un secret par carte.
// Format : un octet de version, 12 octets au hasard, le message chiffré, 16 de contrôle.
// ============================================================================
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace kiwibi {

    class Cipher
    {
    public:
        Cipher() = default;
        ~Cipher();
        Cipher(const Cipher&) = delete;
        Cipher& operator=(const Cipher&) = delete;

        // "secret" : la seconde moitié de la clé de la carte. Elle n'est jamais envoyée.
        bool SetSecret(const std::string& secret);

        // L'adresse MQTT est contrôlée aussi : un message recopié ailleurs est refusé.
        // Vide en cas d'échec : mieux vaut ne rien envoyer qu'envoyer en clair.
        std::string Close(const std::string& topic, const std::string& message) const;
        std::optional<std::string> Open(const std::string& topic, const std::string& closed) const;

    private:
        uint32_t key_ = 0;   // le numéro de la clé dans le coffre de la bibliothèque (psa_key_id_t)
    };

} // namespace kiwibi
