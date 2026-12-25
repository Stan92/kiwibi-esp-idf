#include "Watcher.h"

#include <atomic>
#include <ctime>
#include <mutex>

#include "kiwibi/Client.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif_types.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"

namespace kiwibi {

    namespace {

        const char* const TAG = "kiwibi";
        constexpr const char* kSpace = "kiwibi";
        constexpr const char* kKey = "last_error";
        constexpr int64_t kNoIpAfterUs = 30LL * 1000 * 1000;   // relié au Wi-Fi depuis 30 s, toujours sans adresse
        constexpr int64_t kClockSet = 1700000000;               // avant 2023 : l'heure n'est pas réglée

        // Telle qu'elle est rangée en mémoire permanente.
        struct Saved
        {
            uint8_t error;
            uint32_t count;
            int64_t at;   // 0 : heure inconnue
        };

        std::mutex lock;
        std::optional<LastError> last;
        bool loaded = false;
        std::atomic<bool> watching{false};
        std::atomic<bool> networkUp{false};
        esp_timer_handle_t noIpTimer = nullptr;

        // Sous le verrou.
        void Load()
        {
            if (loaded)
            {
                return;
            }
            loaded = true;
            nvs_handle_t handle;
            if (nvs_open(kSpace, NVS_READONLY, &handle) != ESP_OK)
            {
                return;
            }
            Saved saved = {};
            size_t size = sizeof(saved);
            if (nvs_get_blob(handle, kKey, &saved, &size) == ESP_OK && size == sizeof(saved) && saved.count > 0)
            {
                const ConnectionError error = static_cast<ConnectionError>(saved.error);
                if (ConnectionErrorOf(CodeOf(error)) == error)
                {
                    last = LastError{error, saved.count, saved.at > 0 ? std::optional<int64_t>(saved.at) : std::nullopt};
                }
            }
            nvs_close(handle);
        }

        // Sous le verrou. Sans mémoire permanente (nvs_flash_init pas appelé), l'erreur reste en mémoire vive.
        void Save()
        {
            nvs_handle_t handle;
            if (nvs_open(kSpace, NVS_READWRITE, &handle) != ESP_OK)
            {
                return;
            }
            if (last)
            {
                const Saved saved = {static_cast<uint8_t>(last->error), last->count, last->at.value_or(0)};
                nvs_set_blob(handle, kKey, &saved, sizeof(saved));
            }
            else
            {
                nvs_erase_key(handle, kKey);
            }
            nvs_commit(handle);
            nvs_close(handle);
        }

        // Les raisons d'une coupure du Wi-Fi qui en disent la cause ; les autres (box éteinte, carte
        // qui s'en va) ne sont pas des erreurs de réglage.
        std::optional<ConnectionError> FromWifiReason(uint8_t reason)
        {
            switch (reason)
            {
            case WIFI_REASON_NO_AP_FOUND:
            case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
            case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
            case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
                return ConnectionError::WifiNotFound;
            case WIFI_REASON_AUTH_FAIL:
            case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_HANDSHAKE_TIMEOUT:
                return ConnectionError::WifiPassword;
            default:
                return std::nullopt;
            }
        }

        void StopNoIpTimer()
        {
            if (noIpTimer != nullptr)
            {
                esp_timer_stop(noIpTimer);
            }
        }

        // Appelée par la boucle d'événements d'ESP-IDF (≈ un gestionnaire d'événement en C#).
        void OnWifi(void*, esp_event_base_t base, int32_t id, void* data)
        {
            if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED)
            {
                if (noIpTimer != nullptr)
                {
                    esp_timer_stop(noIpTimer);
                    esp_timer_start_once(noIpTimer, kNoIpAfterUs);
                }
            }
            else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED)
            {
                networkUp.store(false);
                StopNoIpTimer();
                const auto* event = static_cast<const wifi_event_sta_disconnected_t*>(data);
                if (const std::optional<ConnectionError> error = FromWifiReason(event->reason))
                {
                    watcher::Note(*error);
                }
            }
            else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP)
            {
                networkUp.store(true);
                StopNoIpTimer();
            }
            else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP)
            {
                networkUp.store(false);
            }
        }

    } // namespace

    void WatchConnection()
    {
        if (watching.exchange(true))
        {
            return;
        }
        {
            std::lock_guard<std::mutex> guard(lock);
            Load();
        }
        if (noIpTimer == nullptr)
        {
            const esp_timer_create_args_t timer = {
                .callback = [](void*) { watcher::Note(ConnectionError::NoIp); },
                .arg = nullptr,
                .dispatch_method = ESP_TIMER_TASK,
                .name = "kiwibi_no_ip",
                .skip_unhandled_events = true,
            };
            esp_timer_create(&timer, &noIpTimer);
        }
        // Déjà relié (WatchConnection appelée par Start, après le Wi-Fi) : il a une adresse.
        wifi_ap_record_t access = {};
        networkUp.store(esp_wifi_sta_get_ap_info(&access) == ESP_OK);
        if (esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, OnWifi, nullptr, nullptr) != ESP_OK ||
            esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID, OnWifi, nullptr, nullptr) != ESP_OK)
        {
            // Pas encore de boucle d'événements : Start réessaiera.
            ESP_LOGW(TAG, "Wi-Fi pas ecoute : appeler WatchConnection apres esp_event_loop_create_default");
            esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, OnWifi);
            watching.store(false);
            networkUp.store(true);
        }
    }

    std::optional<LastError> LastConnectionError()
    {
        std::lock_guard<std::mutex> guard(lock);
        Load();
        return last;
    }

    namespace watcher {

        void Note(ConnectionError error)
        {
            const std::time_t now = std::time(nullptr);
            std::lock_guard<std::mutex> guard(lock);
            Load();
            last = kiwibi::Note(last, error, now > kClockSet ? std::optional<int64_t>(now) : std::nullopt);
            ESP_LOGW(TAG, "Connexion impossible : %s (%u fois)", CodeOf(error), static_cast<unsigned>(last->count));
            if (WorthSaving(*last))
            {
                Save();
            }
        }

        bool NetworkUp() { return !watching.load() || networkUp.load(); }

        std::optional<LastError> Take()
        {
            std::lock_guard<std::mutex> guard(lock);
            Load();
            std::optional<LastError> taken = last;
            if (taken)
            {
                last.reset();
                Save();
            }
            return taken;
        }

    } // namespace watcher

} // namespace kiwibi
