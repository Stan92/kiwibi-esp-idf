#include "kiwibi/Cipher.h"

#include "psa/crypto.h"

namespace kiwibi {

    namespace {

        constexpr char kVersion = 1;
        constexpr size_t kNonceBytes = 12;
        constexpr size_t kTagBytes = 16;
        constexpr size_t kOverhead = 1 + kNonceBytes + kTagBytes;

        const uint8_t* Bytes(const std::string& text) { return reinterpret_cast<const uint8_t*>(text.data()); }
        uint8_t* Bytes(std::string& text) { return reinterpret_cast<uint8_t*>(text.data()); }

    } // namespace

    Cipher::~Cipher() { psa_destroy_key(key_); }

    bool Cipher::SetSecret(const std::string& secret)
    {
        psa_destroy_key(key_);   // sans effet s'il n'y en a pas
        key_ = 0;

        uint8_t key[32];
        size_t length = 0;
        if (psa_crypto_init() != PSA_SUCCESS ||
            psa_hash_compute(PSA_ALG_SHA_256, Bytes(secret), secret.size(), key, sizeof(key), &length) != PSA_SUCCESS)
        {
            return false;
        }

        psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attributes, PSA_KEY_TYPE_AES);
        psa_set_key_bits(&attributes, 256);
        psa_set_key_algorithm(&attributes, PSA_ALG_GCM);
        psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_ENCRYPT | PSA_KEY_USAGE_DECRYPT);
        const bool imported = psa_import_key(&attributes, key, length, &key_) == PSA_SUCCESS;
        psa_reset_key_attributes(&attributes);
        return imported;
    }

    std::string Cipher::Close(const std::string& topic, const std::string& message) const
    {
        std::string closed(message.size() + kOverhead, '\0');
        closed[0] = kVersion;
        uint8_t* nonce = Bytes(closed) + 1;
        size_t length = 0;
        // Les 12 octets changent à chaque message : deux messages semblables ne se ressemblent pas.
        if (psa_generate_random(nonce, kNonceBytes) != PSA_SUCCESS ||
            psa_aead_encrypt(key_, PSA_ALG_GCM, nonce, kNonceBytes, Bytes(topic), topic.size(), Bytes(message), message.size(),
                             nonce + kNonceBytes, message.size() + kTagBytes, &length) != PSA_SUCCESS)
        {
            return "";
        }
        return closed;
    }

    std::optional<std::string> Cipher::Open(const std::string& topic, const std::string& closed) const
    {
        if (closed.size() < kOverhead || closed[0] != kVersion)
        {
            return std::nullopt;
        }
        std::string message(closed.size() - kOverhead + 1, '\0');   // + 1 : la sortie n'est jamais vide
        const uint8_t* nonce = Bytes(closed) + 1;
        size_t length = 0;
        if (psa_aead_decrypt(key_, PSA_ALG_GCM, nonce, kNonceBytes, Bytes(topic), topic.size(), nonce + kNonceBytes,
                             closed.size() - 1 - kNonceBytes, Bytes(message), message.size(), &length) != PSA_SUCCESS)
        {
            return std::nullopt;
        }
        message.resize(length);
        return message;
    }

} // namespace kiwibi
