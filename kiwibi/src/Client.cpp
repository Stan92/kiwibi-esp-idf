#include "kiwibi/Client.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <ctime>
#include <deque>
#include <mutex>
#include <vector>

#include "kiwibi/Cipher.h"
#include "kiwibi/Vocabulary.h"
#include "Watcher.h"

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_crt_bundle.h"
#include "esp_flash.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_tls_errors.h"
#include "esp_wifi.h"
#include "mqtt_client.h"

namespace kiwibi {

    namespace {

        const char* const TAG = "kiwibi";

        constexpr size_t kMaxWaiting = 60;         // envois gardés en mémoire, hors ligne : une heure à un par minute
        constexpr size_t kMaxExecuted = 32;        // ordres dont on retient la réponse, ou qui l'attendent
        constexpr int64_t kElementsEveryMs = 1000;  // la liste des éléments part au plus une fois par seconde
        constexpr int64_t kResendMs = 60 * 1000;   // sans accusé après ce délai, on renvoie
        constexpr uint64_t kHealthEveryUs = 5ULL * 60 * 1000 * 1000;   // l'état, et sa santé, repartent toutes les 5 minutes

        // Pourquoi la carte a démarré, dans le vocabulaire de Kiwibi.
        const char* RestartReason()
        {
            switch (esp_reset_reason())
            {
            case ESP_RST_POWERON: return Reason::PowerOn;
            case ESP_RST_SW: return Reason::Software;
            case ESP_RST_PANIC: return Reason::Crash;
            case ESP_RST_INT_WDT:
            case ESP_RST_TASK_WDT:
            case ESP_RST_WDT: return Reason::Watchdog;
            case ESP_RST_BROWNOUT: return Reason::Brownout;
            case ESP_RST_DEEPSLEEP: return Reason::Sleep;
            case ESP_RST_EXT: return Reason::Button;
            default: return Reason::Unknown;
            }
        }

        // Pourquoi la connexion au serveur n'a pas pu se faire. Une liaison coupée en cours de route n'en dit rien.
        std::optional<ConnectionError> TransportError(const esp_mqtt_error_codes_t& codes)
        {
            if (codes.error_type != MQTT_ERROR_TYPE_TCP_TRANSPORT)
            {
                return std::nullopt;
            }
            switch (codes.esp_tls_last_esp_err)
            {
            case ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME:
                return ConnectionError::Dns;
            case ESP_ERR_ESP_TLS_FAILED_CONNECT_TO_HOST:
            case ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT:
            case ESP_ERR_ESP_TLS_CANNOT_CREATE_SOCKET:
                return ConnectionError::MqttUnreachable;
            case ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED:
                return ConnectionError::Tls;
            default:
                return codes.esp_tls_stack_err != 0 ? std::optional(ConnectionError::Tls) : std::nullopt;
            }
        }

        Health ReadHealth()
        {
            Health health;
            wifi_ap_record_t access = {};
            if (esp_wifi_sta_get_ap_info(&access) == ESP_OK)
            {
                health.wifi = access.rssi;
            }
            health.uptime = esp_timer_get_time() / 1000000;
            health.lowestHeap = static_cast<int64_t>(esp_get_minimum_free_heap_size());
            return health;
        }

        Hardware ReadHardware()
        {
            Hardware hardware;
            hardware.chip = ChipName(CONFIG_IDF_TARGET);
            esp_chip_info_t chip = {};
            esp_chip_info(&chip);
            hardware.revision = std::to_string(chip.revision / 100) + "." + std::to_string(chip.revision % 100);
            hardware.cores = chip.cores;
            uint32_t bytes = 0;
            if (esp_flash_get_physical_size(nullptr, &bytes) == ESP_OK)   // nullptr : la flash principale
            {
                hardware.flashMb = static_cast<int>(bytes / (1024 * 1024));
            }
            hardware.idf = esp_get_idf_version();
            hardware.built = BuildDay(esp_app_get_description()->date);
            return hardware;
        }

        std::atomic<bool> restartReported{false};   // une fois par démarrage, même si Start est rappelé
        constexpr int kBufferBytes = 4096;
        constexpr const char* kOffline = "{\"online\":false}";

        int64_t NowMs() { return esp_timer_get_time() / 1000; }

        // L'heure, ou 0 tant que la carte ne la connaît pas : elle se croit alors en 1970.
        int64_t Clock()
        {
            const int64_t now = time(nullptr);
            return now > 1700000000 ? now : 0;
        }

        std::string NewId()
        {
            char text[33];
            snprintf(text, sizeof(text), "%08lx%08lx%08lx%08lx", static_cast<unsigned long>(esp_random()),
                     static_cast<unsigned long>(esp_random()), static_cast<unsigned long>(esp_random()),
                     static_cast<unsigned long>(esp_random()));
            return text;
        }

    } // namespace

    struct Client::State
    {
        struct Waiting
        {
            std::string id;
            const char* topic;    // « telemetry » ou « events »
            std::string payload;
            int64_t sentAt = 0;   // 0 : pas encore parti
        };
        struct Executed
        {
            std::string id;
            std::string reply;   // vide : la carte répondra plus tard (Later)
        };

        esp_mqtt_client_handle_t client = nullptr;
        std::atomic<bool> connected{false};
        Connection connection;
        Cipher cipher;
        std::string lastWill;      // le message « hors ligne », chiffré d'avance
        std::string prefix;        // « kiwibi/v1/<appareil>/ »
        std::string statusTopic;
        std::string version;

        struct Known
        {
            std::string first;   // le code de l'ordre
            OrderHandler second;
            std::optional<OrderInfo> info;
        };
        std::vector<Known> handlers;   // fixée avant Start, donc lue sans verrou
        struct KnownElementOrder
        {
            std::string type;   // « light.brightness »
            ElementOrderHandler handler;
        };
        std::vector<KnownElementOrder> elementHandlers;   // de même
        Contract contract;       // de même ; ses ordres sont ceux de « handlers »
        bool described = false;   // Describe a été appelée : le contrat est publié
        PhotoHandler onPhoto;                           // de même
        esp_timer_handle_t elementsTimer = nullptr;     // l'envoi retardé de la liste des éléments
        esp_timer_handle_t healthTimer = nullptr;       // l'état repart toutes les 5 minutes, avec la santé

        std::mutex lock;   // protège ce qui suit. Jamais gardé pendant un appel au client MQTT.
        std::deque<Waiting> waiting;
        Fields states;
        std::deque<Executed> executed;
        std::optional<std::string> elements;   // la dernière liste donnée par la carte, écrite
        std::string elementsSent;              // la dernière partie ; vide après une reconnexion
        int64_t elementsAt = 0;

        // La liste des éléments, gardée par le serveur MQTT. Si la précédente vient de partir,
        // celle-ci attend la fin de la seconde.
        void PublishElements()
        {
            if (!connected.load())
            {
                return;
            }
            std::string payload;
            {
                std::lock_guard<std::mutex> guard(lock);
                if (!elements || *elements == elementsSent)
                {
                    return;
                }
                const int64_t wait = elementsAt + kElementsEveryMs - NowMs();
                if (wait > 0)
                {
                    if (elementsTimer != nullptr && !esp_timer_is_active(elementsTimer))
                    {
                        esp_timer_start_once(elementsTimer, static_cast<uint64_t>(wait) * 1000);
                    }
                    return;
                }
                payload = *elements;
                elementsSent = payload;
                elementsAt = NowMs();
            }
            if (!Publish(prefix + "elements", payload, true))
            {
                std::lock_guard<std::mutex> guard(lock);
                elementsSent.clear();   // à refaire au prochain SetElements, ou à la prochaine connexion
            }
        }

        // Garde la réponse d'un ordre, pour la redonner s'il arrive de nouveau. Vide : elle viendra (Later).
        // Une réponse déjà notée n'est jamais remplacée : Reply a pu passer avant que la fonction ait rendu
        // Later(). Rend faux si l'ordre avait déjà sa réponse.
        bool Remember(const std::string& id, const std::string& reply)
        {
            std::lock_guard<std::mutex> guard(lock);
            const auto found = std::find_if(executed.begin(), executed.end(), [&](const Executed& e) { return e.id == id; });
            if (found != executed.end())
            {
                if (!found->reply.empty())
                {
                    return false;
                }
                found->reply = reply;
                return true;
            }
            if (executed.size() == kMaxExecuted)
            {
                // Le plus ancien qui a déjà sa réponse : un ordre en cours doit pouvoir être répondu.
                const auto finished = std::find_if(executed.begin(), executed.end(), [](const Executed& e) { return !e.reply.empty(); });
                executed.erase(finished != executed.end() ? finished : executed.begin());
            }
            executed.push_back({id, reply});
            return true;
        }


        // Chiffre, puis rend la main tout de suite : c'est la tâche MQTT qui envoie.
        // false : pas de liaison, ou plus assez de mémoire.
        bool Publish(const std::string& topic, const std::string& payload, bool retain = false)
        {
            if (!connected.load())
            {
                return false;
            }
            const std::string closed = cipher.Close(topic, payload);
            return !closed.empty() &&
                   esp_mqtt_client_enqueue(client, topic.c_str(), closed.data(), static_cast<int>(closed.size()), 1, retain, true) >= 0;
        }

        const Hardware hardware = ReadHardware();   // ne change pas tant que le programme tourne

        // lastError : seulement dans le premier état d'une liaison.
        void PublishStatus(std::optional<LastError> lastError = std::nullopt)
        {
            std::vector<std::string> names;
            for (const Known& known : handlers)
            {
                names.push_back(known.first);
            }
            Fields copy;
            {
                std::lock_guard<std::mutex> guard(lock);
                copy = states;
            }
            Health health = ReadHealth();
            health.lastError = lastError;
            Publish(statusTopic, WriteStatus(version, names, copy, described, health, hardware), true);
        }

        // Avant l'état : Kiwibi sait ainsi nommer ce que l'état annonce. Conservé par le serveur.
        void PublishContract()
        {
            if (!described)
            {
                return;
            }
            Contract whole = contract;   // ses sortes d'éléments portent déjà leurs ordres
            for (const Known& known : handlers)
            {
                whole.orders.emplace_back(known.first, known.info);
            }
            const std::string written = WriteContract(whole);
            for (const std::string& warning : ContractWarnings(whole, written))
            {
                ESP_LOGW(TAG, "Contrat : %s", warning.c_str());
            }
            if (written.size() > kMaxContractBytes)
            {
                return;   // il serait refusé en entier : la carte reste décrite par le catalogue
            }
            Publish(prefix + "contract", written, true);
        }

        void Keep(const std::string& id, const char* topic, std::string payload)
        {
            if (payload.empty())
            {
                return;
            }
            {
                std::lock_guard<std::mutex> guard(lock);
                if (waiting.size() == kMaxWaiting)
                {
                    waiting.pop_front();   // le plus ancien est perdu
                }
                waiting.push_back({id, topic, std::move(payload), 0});
            }
            SendWaiting(false);
        }

        // Envoie ce qui n'est pas encore parti ou attend un accusé depuis trop longtemps.
        // Un envoi reçu deux fois ne compte qu'une fois : il garde son identifiant.
        void SendWaiting(bool all)
        {
            if (!connected.load())
            {
                return;
            }
            std::vector<Waiting> due;
            {
                std::lock_guard<std::mutex> guard(lock);
                const int64_t now = NowMs();
                for (Waiting& message : waiting)
                {
                    if (all || message.sentAt == 0 || now - message.sentAt > kResendMs)
                    {
                        message.sentAt = now;
                        due.push_back(message);
                    }
                }
            }
            for (const Waiting& message : due)
            {
                Publish(prefix + message.topic, message.payload);
            }
        }

        void OnAck(const std::string& id, const std::string& payload)
        {
            const std::optional<Ack> ack = ReadAck(payload);
            if (!ack)
            {
                return;
            }
            if (!ack->stored)
            {
                ESP_LOGW(TAG, "Envoi refuse : %s", ack->reason.c_str());
            }
            size_t known = 0;
            {
                std::lock_guard<std::mutex> guard(lock);
                known = std::erase_if(waiting, [&](const Waiting& message) { return message.id == id; });
            }
            if (known == 0 && onPhoto)   // pas gardé ici : c'est une photo
            {
                onPhoto(id, ack->stored);
            }
        }

        void OnOrderReceived(const std::string& id, const std::string& payload)
        {
            const std::string topic = prefix + "replies/" + id;

            // Déjà exécuté : on répond de nouveau, sans recommencer. En cours : la réponse viendra.
            std::optional<std::string> previous;
            {
                std::lock_guard<std::mutex> guard(lock);
                const auto found = std::find_if(executed.begin(), executed.end(), [&](const Executed& e) { return e.id == id; });
                if (found != executed.end())
                {
                    previous = found->reply;
                }
            }
            if (previous)
            {
                if (!previous->empty())
                {
                    Publish(topic, *previous);
                }
                return;
            }

            const std::optional<Order> order = ReadOrder(payload);
            if (!order)
            {
                return;
            }
            // Une lampe ne doit pas s'allumer une heure après la demande.
            const int64_t now = Clock();
            if (now != 0 && order->expiresAt != 0 && order->expiresAt < now)
            {
                ESP_LOGW(TAG, "Ordre « %s » ignore : expire", order->type.c_str());
                return;
            }

            Result result = Execute(id, *order);
            if (result.later)
            {
                ESP_LOGI(TAG, "Ordre « %s » : en cours", order->type.c_str());
                Remember(id, "");
                return;
            }
            ESP_LOGI(TAG, "Ordre « %s » : %s", order->type.c_str(), result.done ? "fait" : "refuse");
            const std::string reply = WriteReply(result.done, result.error);
            Remember(id, reply);
            Publish(topic, reply);
        }

        Result Execute(const std::string& id, const Order& order)
        {
            if (SplitElementOrder(order.type))
            {
                const auto known = std::find_if(elementHandlers.begin(), elementHandlers.end(),
                                                [&](const KnownElementOrder& k) { return k.type == order.type; });
                const auto element = order.data.find(kElementKey);
                if (known == elementHandlers.end())
                {
                    return Refused("ordre inconnu de cette carte");
                }
                if (element == order.data.end() || element->second.empty())
                {
                    return Refused("element manquant");
                }
                Fields data = order.data;
                data.erase(kElementKey);
                return known->handler(id, element->second, data);
            }
            const auto handler = std::find_if(handlers.begin(), handlers.end(), [&](const auto& known) { return known.first == order.type; });
            if (handler == handlers.end())
            {
                return Refused("ordre inconnu de cette carte");
            }
            Result result = handler->second(order.data);
            if (result.later)
            {
                ESP_LOGW(TAG, "Ordre « %s » : Later() est reserve aux ordres d'element, repondu fait", order.type.c_str());
                result = Done();
            }
            return result;
        }

        void OnMessage(const esp_mqtt_event_t& event)
        {
            // Plus long que la mémoire prévue, il arriverait en morceaux : aucun message
            // attendu n'est aussi long.
            if (event.data_len != event.total_data_len)
            {
                return;
            }
            const std::string topic(event.topic, static_cast<size_t>(event.topic_len));
            const std::optional<std::string> payload = cipher.Open(topic, std::string(event.data, static_cast<size_t>(event.data_len)));
            if (!payload)
            {
                ESP_LOGW(TAG, "Message ecarte : il n'est pas chiffre avec la cle de cette carte");
                return;
            }
            const std::string acks = prefix + "acks/";
            const std::string commands = prefix + "commands/";
            if (topic.rfind(acks, 0) == 0)
            {
                OnAck(topic.substr(acks.size()), *payload);
            }
            else if (topic.rfind(commands, 0) == 0)
            {
                OnOrderReceived(topic.substr(commands.size()), *payload);
            }
        }

        // Appelée par la tâche du client MQTT (≈ un gestionnaire d'événement en C#).
        static void OnEvent(void* self, esp_event_base_t, int32_t id, void* data)
        {
            State& state = *static_cast<State*>(self);
            const esp_mqtt_event_t& event = *static_cast<esp_mqtt_event_t*>(data);
            switch (static_cast<esp_mqtt_event_id_t>(id))
            {
            case MQTT_EVENT_CONNECTED:
                ESP_LOGI(TAG, "Relie a Kiwibi");
                state.connected.store(true);
                esp_mqtt_client_subscribe(state.client, (state.prefix + "acks/+").c_str(), 1);
                esp_mqtt_client_subscribe(state.client, (state.prefix + "commands/+").c_str(), 1);
                state.PublishContract();
                state.PublishStatus(watcher::Take());
                {
                    std::lock_guard<std::mutex> guard(state.lock);
                    state.elementsSent.clear();   // la liste repart à chaque connexion
                }
                state.PublishElements();
                state.SendWaiting(true);
                break;
            case MQTT_EVENT_DISCONNECTED:
                if (state.connected.exchange(false))
                {
                    ESP_LOGW(TAG, "Liaison avec Kiwibi coupee");
                }
                break;
            case MQTT_EVENT_DATA:
                state.OnMessage(event);
                break;
            case MQTT_EVENT_ERROR:
                if (event.error_handle == nullptr)
                {
                    break;
                }
                if (event.error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED)
                {
                    ESP_LOGE(TAG, "Kiwibi refuse la cle de cette carte");
                    watcher::Note(ConnectionError::MqttRefused);
                }
                else if (const std::optional<ConnectionError> error = TransportError(*event.error_handle);
                         error && !state.connected.load() && watcher::NetworkUp())
                {
                    watcher::Note(*error);
                }
                break;
            default:
                break;
            }
        }
    };

    Client::Client() : state_(std::make_unique<State>()) {}
    Client::~Client()
    {
        Stop();
        for (esp_timer_handle_t timer : {state_->elementsTimer, state_->healthTimer})
        {
            if (timer != nullptr)
            {
                esp_timer_stop(timer);
                esp_timer_delete(timer);
            }
        }
    }

    void Client::OnOrder(const std::string& type, OrderHandler handler) { state_->handlers.push_back({type, std::move(handler), std::nullopt}); }

    void Client::OnOrder(const std::string& type, OrderInfo info, OrderHandler handler)
    {
        state_->handlers.push_back({type, std::move(handler), std::move(info)});
    }

    void Client::Describe(const std::string& model, const std::string& name, const std::string& maker)
    {
        state_->contract.model = model;
        state_->contract.name = name;
        state_->contract.maker = maker;
        state_->described = true;
    }

    void Client::SetCategory(const std::string& category) { state_->contract.category = category; }

    void Client::SetLanguage(const std::string& language) { state_->contract.language = language; }

    void Client::Translate(const std::string& language, Texts texts)
    {
        auto& all = state_->contract.texts;
        auto found = std::find_if(all.begin(), all.end(), [&](const auto& l) { return l.first == language; });
        if (found == all.end())
        {
            all.emplace_back(language, std::move(texts));
            return;
        }
        found->second.insert(found->second.end(), std::make_move_iterator(texts.begin()), std::make_move_iterator(texts.end()));
    }

    void Client::DescribeElementKind(const std::string& kind, const std::string& name, const std::string& group)
    {
        ElementKindInfo info;
        info.kind = kind;
        info.name = name;
        info.group = group;
        state_->contract.kinds.push_back(std::move(info));
    }

    namespace {

        // La sorte déclarée par DescribeElementKind, ou nullptr : la faute est écrite dans le journal.
        ElementKindInfo* FindKind(Contract& contract, const std::string& kind, const char* caller)
        {
            for (ElementKindInfo& known : contract.kinds)
            {
                if (known.kind == kind)
                {
                    return &known;
                }
            }
            ESP_LOGE(TAG, "%s « %s » : sorte non declaree (DescribeElementKind d'abord)", caller, kind.c_str());
            return nullptr;
        }

    } // namespace

    void Client::DescribeElementState(const std::string& kind, ElementStateInfo info)
    {
        if (ElementKindInfo* known = FindKind(state_->contract, kind, "DescribeElementState"))
        {
            known->states.push_back(std::move(info));
        }
    }

    void Client::SetElementCategory(const std::string& kind, const std::string& category)
    {
        if (ElementKindInfo* known = FindKind(state_->contract, kind, "SetElementCategory"))
        {
            known->category = category;
        }
    }

    void Client::OnElementOrder(const std::string& kind, const std::string& code, OrderInfo info, ElementOrderHandler handler)
    {
        ElementKindInfo* found = FindKind(state_->contract, kind, "OnElementOrder");
        if (found == nullptr)
        {
            return;
        }
        found->orders.emplace_back(code, std::move(info));
        state_->elementHandlers.push_back({kind + "." + code, std::move(handler)});
    }

    bool Client::SetElements(const std::vector<Element>& elements)
    {
        std::string problem;
        std::string written = WriteElements(elements, &problem);
        if (written.empty())
        {
            ESP_LOGE(TAG, "Liste des elements refusee : %s", problem.c_str());
            return false;
        }
        {
            std::lock_guard<std::mutex> guard(state_->lock);
            state_->elements = std::move(written);
        }
        // Même sans changement : un envoi refusé (mémoire ou file pleine) est ainsi refait. Une liste
        // déjà partie ne repart pas.
        state_->PublishElements();
        return true;
    }

    void Client::Reply(const std::string& order, const Result& result)
    {
        const std::string reply = WriteReply(result.done, result.error);
        if (!state_->Remember(order, reply))
        {
            return;   // déjà répondu
        }
        ESP_LOGI(TAG, "Ordre %s : %s", order.c_str(), result.done ? "fait" : "refuse");
        state_->Publish(state_->prefix + "replies/" + order, reply);
    }

    void Client::DescribeMeasure(MeasureInfo measure) { state_->contract.measures.push_back(std::move(measure)); }
    void Client::DescribeEvent(EventInfo event) { state_->contract.events.push_back(std::move(event)); }

    bool Client::Start(const std::string& connectionCode, const std::string& version)
    {
        const std::optional<Connection> connection = ReadConnection(connectionCode);
        if (!connection)
        {
            return false;
        }
        Stop();
        WatchConnection();   // sans effet si l'application l'a déjà appelée

        State& state = *state_;
        state.connection = *connection;   // gardée : le client MQTT lit le certificat à chaque connexion
        state.version = version;
        if (!IsVersion(version))
        {
            // Rien n'est refusé : Kiwibi montre la version telle quelle.
            ESP_LOGW(TAG, "Version « %s » : la forme attendue est « 1.2.0 » (PROJECT_VER du CMakeLists.txt du projet)", version.c_str());
        }
        state.prefix = connection->root + "/v1/" + connection->device + "/";
        state.statusTopic = state.prefix + "status";
        if (!state.cipher.SetSecret(connection->secret))
        {
            return false;
        }
        state.lastWill = state.cipher.Close(state.statusTopic, kOffline);
        if (state.elementsTimer == nullptr)
        {
            const esp_timer_create_args_t timer = {
                .callback = [](void* self) { static_cast<State*>(self)->PublishElements(); },
                .arg = &state,
                .dispatch_method = ESP_TIMER_TASK,
                .name = "kiwibi_elements",
                .skip_unhandled_events = true,
            };
            esp_timer_create(&timer, &state.elementsTimer);
        }
        if (state.healthTimer == nullptr)
        {
            const esp_timer_create_args_t timer = {
                .callback =
                    [](void* self)
                {
                    State& state = *static_cast<State*>(self);
                    if (state.connected.load())
                    {
                        state.PublishStatus();
                    }
                },
                .arg = &state,
                .dispatch_method = ESP_TIMER_TASK,
                .name = "kiwibi_health",
                .skip_unhandled_events = true,
            };
            if (esp_timer_create(&timer, &state.healthTimer) == ESP_OK)
            {
                esp_timer_start_periodic(state.healthTimer, kHealthEveryUs);
            }
        }
        if (!restartReported.exchange(true))
        {
            // Gardé comme tout événement, il part dès la première connexion : Kiwibi sait si la carte plante.
            Report(Event::Restarted, {{"reason", RestartReason()}});
        }

        esp_mqtt_client_config_t config = {};
        config.broker.address.uri = state.connection.address.c_str();
        if (state.connection.certificate.empty())
        {
            config.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
        }
        else
        {
            config.broker.verification.certificate = state.connection.certificate.c_str();
            // Cette autorité n'a signé qu'un seul certificat, celui de ce serveur : le
            // reconnaître suffit, et l'adresse de la machine peut changer.
            config.broker.verification.skip_cert_common_name_check = true;
        }
        config.credentials.username = state.connection.device.c_str();
        config.credentials.client_id = state.connection.device.c_str();
        config.credentials.authentication.password = state.connection.password.c_str();
        // Publié par le serveur lui-même si la carte disparaît sans prévenir.
        config.session.last_will.topic = state.statusTopic.c_str();
        config.session.last_will.msg = state.lastWill.data();
        config.session.last_will.msg_len = static_cast<int>(state.lastWill.size());
        config.session.last_will.qos = 1;
        config.session.last_will.retain = true;
        config.session.keepalive = 30;
        config.buffer.size = kBufferBytes;
        config.task.stack_size = 8 * 1024;   // le chiffrement et les ordres s'y exécutent

        state.client = esp_mqtt_client_init(&config);
        return state.client != nullptr &&
               esp_mqtt_client_register_event(state.client, MQTT_EVENT_ANY, State::OnEvent, &state) == ESP_OK &&
               esp_mqtt_client_start(state.client) == ESP_OK;
    }

    void Client::Stop()
    {
        State& state = *state_;
        if (state.client == nullptr)
        {
            return;
        }
        if (state.connected.load())
        {
            esp_mqtt_client_publish(state.client, state.statusTopic.c_str(), state.lastWill.data(),
                                    static_cast<int>(state.lastWill.size()), 1, true);
        }
        state.connected.store(false);   // plus aucun envoi ne commence
        esp_mqtt_client_stop(state.client);
        esp_mqtt_client_destroy(state.client);
        state.client = nullptr;
    }

    bool Client::IsConnected() const { return state_->connected.load(); }

    void Client::Measure(const Values& values)
    {
        const std::string id = NewId();
        state_->Keep(id, "telemetry", WriteMeasures(id, Clock(), values));
    }

    void Client::Report(const std::string& type, const Fields& data)
    {
        const std::string id = NewId();
        state_->Keep(id, "events", WriteReport(id, Clock(), type, data));
    }

    bool Client::SendPhoto(const std::string& id, int64_t at, const std::string& type, const Fields& data,
                           const uint8_t* jpeg, size_t size)
    {
        return IsConnected() && state_->Publish(state_->prefix + "photos", WritePhoto(id, at, type, data, jpeg, size));
    }

    void Client::OnPhotoAnswered(PhotoHandler handler) { state_->onPhoto = std::move(handler); }

    void Client::SetState(const Fields& values)
    {
        {
            std::lock_guard<std::mutex> guard(state_->lock);
            const Fields before = state_->states;
            for (const auto& [name, value] : values)
            {
                state_->states[name] = value;
            }
            if (state_->states == before)
            {
                return;
            }
        }
        state_->PublishStatus();
    }

} // namespace kiwibi
