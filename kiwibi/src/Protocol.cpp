#include "kiwibi/Protocol.h"

#include "kiwibi/Contract.h"
#include "kiwibi/Vocabulary.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>

#include "cJSON.h"

namespace kiwibi {

    namespace {

        // Libère l'arbre JSON tout seul, même en cas de sortie anticipée (≈ « using » en C#).
        struct JsonDeleter
        {
            void operator()(cJSON* json) const { cJSON_Delete(json); }
        };
        using Json = std::unique_ptr<cJSON, JsonDeleter>;

        Json Parse(const std::string& text)
        {
            Json json(cJSON_ParseWithLength(text.data(), text.size()));
            return cJSON_IsObject(json.get()) ? std::move(json) : nullptr;
        }

        std::string Text(const cJSON* json, const char* name)
        {
            const char* value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, name));
            return value == nullptr ? "" : value;
        }

        std::string Write(const Json& json)
        {
            std::unique_ptr<char, decltype(&cJSON_free)> text(cJSON_PrintUnformatted(json.get()), cJSON_free);
            return text == nullptr ? "" : text.get();
        }

        void AddFields(cJSON* json, const char* name, const Fields& fields)
        {
            cJSON* object = cJSON_AddObjectToObject(json, name);
            for (const auto& [key, value] : fields)
            {
                cJSON_AddStringToObject(object, key.c_str(), value.c_str());
            }
        }

        // Ce qui est vide n'est pas écrit : le contrat reste court.
        void AddText(cJSON* json, const char* name, const std::string& value)
        {
            if (!value.empty())
            {
                cJSON_AddStringToObject(json, name, value.c_str());
            }
        }

        constexpr int kContractFormat = 1;

        // Un ordre décrit, dans la liste de la carte ou dans celle d'une sorte d'élément.
        void AddOrder(cJSON* orders, const std::string& code, const OrderInfo& info);
        void AddChoices(cJSON* field, const std::vector<Choice>& choices);

        // « light », « brightness » : minuscules, chiffres et « _ », commençant par une lettre.
        bool IsCode(const std::string& text)
        {
            if (text.empty() || text.size() > 40 || !std::islower(static_cast<unsigned char>(text[0])))
            {
                return false;
            }
            for (const char c : text)
            {
                if (!std::islower(static_cast<unsigned char>(c)) && !std::isdigit(static_cast<unsigned char>(c)) && c != '_')
                {
                    return false;
                }
            }
            return true;
        }

        void AddAbout(cJSON* json, const std::string& about, bool confidential)
        {
            AddText(json, "about", about);
            if (confidential)
            {
                cJSON_AddTrueToObject(json, "confidential");
            }
        }

        // Le caractère UTF-8 qui commence en « at », et sa longueur ; 0 s'il est mal écrit.
        char32_t ReadUtf8(const std::string& text, size_t at, size_t& length)
        {
            const auto byte = [&](size_t i) { return static_cast<unsigned char>(text[i]); };
            const unsigned char first = byte(at);
            length = first < 0x80 ? 1 : (first >> 5) == 0x6 ? 2 : (first >> 4) == 0xE ? 3 : (first >> 3) == 0x1E ? 4 : 0;
            if (length == 0 || at + length > text.size())
            {
                length = 1;
                return 0;
            }
            char32_t value = length == 1 ? first : first & (0x7F >> length);
            for (size_t i = 1; i < length; i++)
            {
                if ((byte(at + i) >> 6) != 0x2)
                {
                    return 0;
                }
                value = (value << 6) | (byte(at + i) & 0x3F);
            }
            return value;
        }

        // Retour à la ligne, caractère invisible, qui inverse le sens de lecture, réservé, ou hors du plan de base
        // (les émojis) : la règle du serveur.
        bool IsHidden(char32_t c)
        {
            return c < 0x20 || (c >= 0x7F && c <= 0x9F) || c == 0xAD || (c >= 0x600 && c <= 0x605) || c == 0x61C ||
                   c == 0x6DD || c == 0x70F || c == 0x180E || (c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E) ||
                   (c >= 0x2060 && c <= 0x206F) || c == 0xFEFF || (c >= 0xFFF9 && c <= 0xFFFB) || (c >= 0xD800 && c <= 0xF8FF) ||
                   c >= 0x10000;
        }

        bool IsLetter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

        Json NewMessage(const std::string& id, int64_t at)
        {
            Json json(cJSON_CreateObject());
            cJSON_AddStringToObject(json.get(), "id", id.c_str());
            if (at > 0)
            {
                cJSON_AddStringToObject(json.get(), "at", WriteDate(at).c_str());
            }
            return json;
        }

        constexpr size_t kKeyLength = 64;

        // Identifiant et clé : lettres et chiffres seulement.
        bool IsPlain(const std::string& text)
        {
            for (const char c : text)
            {
                if (!std::isalnum(static_cast<unsigned char>(c)))
                {
                    return false;
                }
            }
            return !text.empty();
        }

        // Le nombre de jours entre 1970 et cette date (calendrier grégorien). mktime ne
        // convient pas : elle compte dans le fuseau horaire de la carte.
        int64_t DaysSince1970(int year, int month, int day)
        {
            year -= month <= 2 ? 1 : 0;
            const int era = year / 400;
            const int yearOfEra = year - era * 400;
            const int dayOfYear = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
            const int dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
            return static_cast<int64_t>(era) * 146097 + dayOfEra - 719468;
        }

    } // namespace

    std::optional<Connection> ReadConnection(const std::string& code)
    {
        // Les espaces et retours à la ligne d'un copier-coller ne comptent pas.
        std::string text;
        for (const char c : code)
        {
            if (!std::isspace(static_cast<unsigned char>(c)))
            {
                text += c;
            }
        }

        const std::string scheme = "mqtts://";
        const size_t hash = text.find('#');
        const std::string url = text.substr(0, hash);
        const size_t at = url.find('@');
        const size_t colon = url.find(':', scheme.size());
        const size_t slash = at == std::string::npos ? at : url.find('/', at);
        if (url.rfind(scheme, 0) != 0 || slash == std::string::npos || colon > at)
        {
            return std::nullopt;
        }

        Connection connection;
        connection.device = url.substr(scheme.size(), colon - scheme.size());
        const std::string key = url.substr(colon + 1, at - colon - 1);
        if (!IsPlain(key) || key.size() != kKeyLength)
        {
            return std::nullopt;
        }
        connection.password = key.substr(0, kKeyLength / 2);
        connection.secret = key.substr(kKeyLength / 2);
        connection.address = scheme + url.substr(at + 1, slash - at - 1);
        connection.root = url.substr(slash + 1);
        if (!IsPlain(connection.device) || connection.address == scheme ||
            connection.root.empty() || connection.root.find_first_of("/+#") != std::string::npos)
        {
            return std::nullopt;
        }

        if (hash != std::string::npos)
        {
            // Le format PEM : le même texte, en lignes de 64 caractères, entre deux titres.
            const std::string body = text.substr(hash + 1);
            if (body.size() < 100)
            {
                return std::nullopt;   // code coupé pendant la copie
            }
            connection.certificate = "-----BEGIN CERTIFICATE-----\n";
            for (size_t i = 0; i < body.size(); i += 64)
            {
                connection.certificate += body.substr(i, 64) + "\n";
            }
            connection.certificate += "-----END CERTIFICATE-----\n";
        }
        return connection;
    }

    std::optional<Order> ReadOrder(const std::string& json)
    {
        const Json root = Parse(json);
        Order order;
        order.type = Text(root.get(), "type");
        if (order.type.empty())
        {
            return std::nullopt;
        }

        const std::string expiresAt = Text(root.get(), "expiresAt");
        order.expiresAt = ReadDate(expiresAt);
        if (!expiresAt.empty() && order.expiresAt == 0)
        {
            return std::nullopt;   // une limite illisible : mieux vaut ne rien faire
        }

        const cJSON* field = nullptr;
        cJSON_ArrayForEach(field, cJSON_GetObjectItemCaseSensitive(root.get(), "data"))
        {
            if (cJSON_IsString(field) && field->string != nullptr)
            {
                order.data[field->string] = field->valuestring;
            }
        }
        return order;
    }

    std::optional<Ack> ReadAck(const std::string& json)
    {
        const Json root = Parse(json);
        const std::string status = Text(root.get(), "status");
        if (status != "stored" && status != "rejected")
        {
            return std::nullopt;
        }
        return Ack{status == "stored", Text(root.get(), "reason")};
    }

    std::string WriteMeasures(const std::string& id, int64_t at, const Values& values)
    {
        const Json json = NewMessage(id, at);
        cJSON* object = cJSON_AddObjectToObject(json.get(), "values");
        int count = 0;
        for (const auto& [name, value] : values)
        {
            // JSON ne sait pas écrire « pas un nombre » : un capteur en panne est omis.
            if (std::isfinite(value))
            {
                cJSON_AddNumberToObject(object, name.c_str(), value);
                count++;
            }
        }
        return count == 0 ? "" : Write(json);
    }

    std::string WriteReport(const std::string& id, int64_t at, const std::string& type, const Fields& data)
    {
        const Json json = NewMessage(id, at);
        cJSON_AddStringToObject(json.get(), "type", type.c_str());
        AddFields(json.get(), "data", data);
        return Write(json);
    }

    std::string WritePhoto(const std::string& id, int64_t at, const std::string& type, const Fields& data,
                           const uint8_t* jpeg, size_t size)
    {
        std::string message = WriteReport(id, at, type, data);
        message.reserve(message.size() + 1 + size);
        message += '\n';
        message.append(reinterpret_cast<const char*>(jpeg), size);
        return message;
    }

    std::string WriteReply(bool done, const std::string& error)
    {
        const Json json(cJSON_CreateObject());
        cJSON_AddStringToObject(json.get(), "status", done ? "done" : "failed");
        if (!error.empty())
        {
            cJSON_AddStringToObject(json.get(), "error", error.c_str());
        }
        return Write(json);
    }

    bool IsVersion(const std::string& text)
    {
        int numbers = 0;
        size_t digits = 0;
        for (const char c : text)
        {
            if (std::isdigit(static_cast<unsigned char>(c)))
            {
                ++digits;
            }
            else if (c == '.' && digits > 0 && numbers < 2)
            {
                ++numbers;
                digits = 0;
            }
            else
            {
                return false;
            }
        }
        return numbers == 2 && digits > 0;
    }

    namespace
    {
        constexpr std::pair<ConnectionError, const char*> kErrorCodes[] = {
            {ConnectionError::WifiNotFound, "wifi_not_found"}, {ConnectionError::WifiPassword, "wifi_password"},
            {ConnectionError::NoIp, "no_ip"},                  {ConnectionError::Dns, "dns"},
            {ConnectionError::Tls, "tls"},                     {ConnectionError::MqttRefused, "mqtt_refused"},
            {ConnectionError::MqttUnreachable, "mqtt_unreachable"},
        };
    }

    const char* CodeOf(ConnectionError error)
    {
        for (const auto& [known, code] : kErrorCodes)
        {
            if (known == error)
            {
                return code;
            }
        }
        return "mqtt_unreachable";
    }

    std::optional<ConnectionError> ConnectionErrorOf(const std::string& code)
    {
        for (const auto& [error, known] : kErrorCodes)
        {
            if (code == known)
            {
                return error;
            }
        }
        return std::nullopt;
    }

    LastError Note(const std::optional<LastError>& last, ConnectionError error, std::optional<int64_t> at)
    {
        const uint32_t count = last && last->error == error && last->count < UINT32_MAX ? last->count + 1 : 1;
        return {error, count, at};
    }

    bool WorthSaving(const LastError& error) { return error.count > 0 && (error.count & (error.count - 1)) == 0; }

    std::string ChipName(const std::string& target)
    {
        constexpr size_t kFamily = 5;   // « esp32 »
        std::string name;
        for (const char c : target)
        {
            if (name.size() == kFamily)
            {
                name += '-';
            }
            name += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        return name;
    }

    std::string BuildDay(const std::string& compiled)
    {
        constexpr const char* kMonths = "JanFebMarAprMayJunJulAugSepOctNovDec";
        char month[4] = {};
        int day = 0;
        int year = 0;
        if (std::sscanf(compiled.c_str(), "%3s %d %d", month, &day, &year) != 3 || day < 1 || day > 31 || year < 2000 || year > 9999)
        {
            return "";
        }
        const char* found = std::strstr(kMonths, month);
        if (std::strlen(month) != 3 || found == nullptr || (found - kMonths) % 3 != 0)
        {
            return "";
        }
        char text[40];   // assez pour trois « int » quelconques : le compilateur ne sait pas qu'ils sont bornés
        std::snprintf(text, sizeof(text), "%04d-%02d-%02d", year, static_cast<int>((found - kMonths) / 3) + 1, day);
        return text;
    }

    std::string WriteStatus(const std::string& version, const std::vector<std::string>& capabilities, const Fields& state,
                            bool described, const Health& health, const Hardware& hardware)
    {
        const Json json(cJSON_CreateObject());
        cJSON_AddBoolToObject(json.get(), "online", true);
        cJSON_AddStringToObject(json.get(), "version", version.c_str());
        cJSON_AddStringToObject(json.get(), "sdk", kSdkVersion);
        cJSON* names = cJSON_AddArrayToObject(json.get(), "capabilities");
        for (const std::string& name : capabilities)
        {
            cJSON_AddItemToArray(names, cJSON_CreateString(name.c_str()));
        }
        AddFields(json.get(), "state", state);
        if (described)
        {
            cJSON_AddNumberToObject(json.get(), "contract", kContractFormat);
        }
        if (health.wifi || health.uptime || health.lowestHeap || health.lastError)
        {
            cJSON* values = cJSON_AddObjectToObject(json.get(), "health");
            if (health.wifi)
            {
                cJSON_AddNumberToObject(values, "wifi", *health.wifi);
            }
            if (health.uptime)
            {
                cJSON_AddNumberToObject(values, "uptime", static_cast<double>(*health.uptime));
            }
            if (health.lowestHeap)
            {
                cJSON_AddNumberToObject(values, "lowest_heap", static_cast<double>(*health.lowestHeap));
            }
            if (health.lastError)
            {
                cJSON* last = cJSON_AddObjectToObject(values, "last_error");
                cJSON_AddStringToObject(last, "code", CodeOf(health.lastError->error));
                cJSON_AddNumberToObject(last, "count", health.lastError->count);
                if (health.lastError->at)
                {
                    cJSON_AddNumberToObject(last, "at", static_cast<double>(*health.lastError->at));
                }
            }
        }
        if (!hardware.chip.empty())
        {
            cJSON* values = cJSON_AddObjectToObject(json.get(), "hardware");
            AddText(values, "chip", hardware.chip);
            AddText(values, "revision", hardware.revision);
            if (hardware.cores > 0)
            {
                cJSON_AddNumberToObject(values, "cores", hardware.cores);
            }
            if (hardware.flashMb > 0)
            {
                cJSON_AddNumberToObject(values, "flash_mb", hardware.flashMb);
            }
            AddText(values, "idf", hardware.idf);
            AddText(values, "built", hardware.built);
        }
        return Write(json);
    }

    Parameter Of(std::string kind, std::string code)
    {
        Parameter parameter;
        parameter.code = std::move(code);
        parameter.kind = std::move(kind);
        return parameter;
    }

    Parameter Text(std::string code, int maxLength)
    {
        Parameter parameter = Of("text", std::move(code));
        if (maxLength > 0)
        {
            parameter.max = maxLength;
        }
        return parameter;
    }

    Parameter Number(std::string code, double min, double max, std::string unit)
    {
        Parameter parameter = Of("number", std::move(code));
        parameter.min = min;
        parameter.max = max;
        parameter.unit = std::move(unit);
        return parameter;
    }

    Parameter Switch(std::string code) { return Of("switch", std::move(code)); }
    Parameter Color(std::string code) { return Of("color", std::move(code)); }
    Parameter Time(std::string code) { return Of("time", std::move(code)); }
    Parameter Days(std::string code) { return Of("days", std::move(code)); }

    Parameter Choose(std::string code, std::vector<Choice> choices)
    {
        Parameter parameter = Of("choice", std::move(code));
        parameter.choices = std::move(choices);
        return parameter;
    }

    Parameter ChooseFrom(std::string code, std::string setting)
    {
        Parameter parameter = Of("text", std::move(code));
        parameter.from = std::move(setting);
        return parameter;
    }

    std::string WriteContract(const Contract& contract)
    {
        const Json json(cJSON_CreateObject());
        cJSON_AddNumberToObject(json.get(), "contract", kContractFormat);
        cJSON_AddStringToObject(json.get(), "model", contract.model.c_str());
        cJSON_AddStringToObject(json.get(), "name", contract.name.c_str());
        AddText(json.get(), "maker", contract.maker);
        AddText(json.get(), "category", contract.category);
        AddText(json.get(), "language", contract.language);

        cJSON* measures = cJSON_AddArrayToObject(json.get(), "measures");
        for (const MeasureInfo& measure : contract.measures)
        {
            cJSON* item = cJSON_CreateObject();
            cJSON_AddItemToArray(measures, item);
            cJSON_AddStringToObject(item, "code", measure.code.c_str());
            cJSON_AddStringToObject(item, "name", measure.name.c_str());
            AddText(item, "unit", measure.unit);
            cJSON_AddNumberToObject(item, "decimals", measure.decimals);
            AddAbout(item, measure.about, measure.confidential);
        }

        cJSON* events = cJSON_AddArrayToObject(json.get(), "events");
        for (const EventInfo& event : contract.events)
        {
            cJSON* item = cJSON_CreateObject();
            cJSON_AddItemToArray(events, item);
            cJSON_AddStringToObject(item, "code", event.code.c_str());
            cJSON_AddStringToObject(item, "name", event.name.c_str());
            if (event.alert)
            {
                cJSON_AddTrueToObject(item, "alert");
            }
            AddAbout(item, event.about, event.confidential);
        }

        cJSON* orders = cJSON_AddArrayToObject(json.get(), "orders");
        for (const auto& [code, info] : contract.orders)
        {
            if (info)
            {
                AddOrder(orders, code, *info);
            }
            else
            {
                cJSON_AddItemToArray(orders, cJSON_CreateString(code.c_str()));
            }
        }

        if (!contract.kinds.empty())
        {
            cJSON* kinds = cJSON_AddArrayToObject(json.get(), "elements");
            for (const ElementKindInfo& kind : contract.kinds)
            {
                cJSON* item = cJSON_CreateObject();
                cJSON_AddItemToArray(kinds, item);
                cJSON_AddStringToObject(item, "kind", kind.kind.c_str());
                cJSON_AddStringToObject(item, "name", kind.name.c_str());
                AddText(item, "group", kind.group);
                cJSON* list = cJSON_AddArrayToObject(item, "orders");
                for (const auto& [code, info] : kind.orders)
                {
                    AddOrder(list, code, info);
                }
                AddText(item, "category", kind.category);
                if (!kind.states.empty())
                {
                    cJSON* states = cJSON_AddArrayToObject(item, "states");
                    for (const ElementStateInfo& state : kind.states)
                    {
                        cJSON* field = cJSON_CreateObject();
                        cJSON_AddItemToArray(states, field);
                        cJSON_AddStringToObject(field, "code", state.value.code.c_str());
                        cJSON_AddStringToObject(field, "name", state.name.c_str());
                        cJSON_AddStringToObject(field, "kind", state.value.kind.c_str());
                        AddText(field, "unit", state.value.unit);
                        if (state.alert)
                        {
                            cJSON_AddTrueToObject(field, "alert");
                        }
                        AddChoices(field, state.value.choices);
                    }
                }
            }
        }

        if (!contract.texts.empty())
        {
            cJSON* texts = cJSON_AddObjectToObject(json.get(), "texts");
            for (const auto& [language, list] : contract.texts)
            {
                cJSON* one = cJSON_GetObjectItemCaseSensitive(texts, language.c_str());
                if (one == nullptr)
                {
                    one = cJSON_AddObjectToObject(texts, language.c_str());
                }
                for (const auto& [key, text] : list)
                {
                    // La dernière traduction d'une clé l'emporte.
                    cJSON_DeleteItemFromObjectCaseSensitive(one, key.c_str());
                    cJSON_AddStringToObject(one, key.c_str(), text.c_str());
                }
            }
        }
        return Write(json);
    }

    namespace Key {
        std::string Name() { return "name"; }
        std::string Signal(const std::string& code) { return "signal:" + code; }
        std::string About(const std::string& code) { return "about:signal:" + code; }
        std::string Order(const std::string& code) { return "order:" + code; }
        std::string OrderAbout(const std::string& code) { return "about:order:" + code; }
        std::string Warning(const std::string& order) { return "warning:" + order; }
        std::string Parameter(const std::string& order, const std::string& parameter) { return "parameter:" + order + ":" + parameter; }
        std::string Choice(const std::string& order, const std::string& parameter, const std::string& choice)
        {
            return "choice:" + order + ":" + parameter + ":" + choice;
        }
        std::string Group(const std::string& name) { return "group:" + name; }
        std::string Kind(const std::string& kind) { return "kind:" + kind; }
        std::string State(const std::string& kind, const std::string& code) { return "state:" + kind + "." + code; }
        std::string StateChoice(const std::string& kind, const std::string& code, const std::string& choice)
        {
            return State(kind, code) + ":" + choice;
        }
    } // namespace Key

    namespace {

        void AddOrderKeys(std::vector<std::string>& keys, const std::string& code, const OrderInfo& info)
        {
            keys.push_back(Key::Order(code));
            if (!info.about.empty())
            {
                keys.push_back(Key::OrderAbout(code));
            }
            if (!info.warning.empty())
            {
                keys.push_back(Key::Warning(code));
            }
            if (!info.group.empty())
            {
                keys.push_back(Key::Group(info.group));
            }
            for (const Parameter& parameter : info.parameters)
            {
                keys.push_back(Key::Parameter(code, parameter.code));
                for (const Choice& choice : parameter.choices)
                {
                    keys.push_back(Key::Choice(code, parameter.code, choice.code));
                }
            }
        }

        // Les clés que Kiwibi gardera : celles des textes que le contrat décrit.
        std::vector<std::string> TextKeys(const Contract& contract)
        {
            std::vector<std::string> keys{Key::Name()};
            for (const MeasureInfo& measure : contract.measures)
            {
                keys.push_back(Key::Signal(measure.code));
                if (!measure.about.empty())
                {
                    keys.push_back(Key::About(measure.code));
                }
            }
            for (const EventInfo& event : contract.events)
            {
                keys.push_back(Key::Signal(event.code));
                if (!event.about.empty())
                {
                    keys.push_back(Key::About(event.code));
                }
            }
            for (const auto& [code, info] : contract.orders)
            {
                if (info)
                {
                    AddOrderKeys(keys, code, *info);
                }
            }
            for (const ElementKindInfo& kind : contract.kinds)
            {
                keys.push_back(Key::Kind(kind.kind));
                if (!kind.group.empty())
                {
                    keys.push_back(Key::Group(kind.group));
                }
                for (const auto& [code, info] : kind.orders)
                {
                    AddOrderKeys(keys, kind.kind + "." + code, info);
                }
                for (const ElementStateInfo& state : kind.states)
                {
                    keys.push_back(Key::State(kind.kind, state.value.code));
                    for (const Choice& choice : state.value.choices)
                    {
                        keys.push_back(Key::StateChoice(kind.kind, state.value.code, choice.code));
                    }
                }
            }
            return keys;
        }

        bool IsLanguage(const std::string& code)
        {
            return code.size() == 2 && std::islower(static_cast<unsigned char>(code[0])) != 0 &&
                   std::islower(static_cast<unsigned char>(code[1])) != 0;
        }

    } // namespace

    namespace {

        void AddChoices(cJSON* field, const std::vector<Choice>& choices)
        {
            if (choices.empty())
            {
                return;
            }
            cJSON* list = cJSON_AddArrayToObject(field, "choices");
            for (const Choice& choice : choices)
            {
                cJSON* option = cJSON_CreateObject();
                cJSON_AddItemToArray(list, option);
                cJSON_AddStringToObject(option, "code", choice.code.c_str());
                cJSON_AddStringToObject(option, "name", choice.name.c_str());
            }
        }

        void AddOrder(cJSON* orders, const std::string& code, const OrderInfo& order)
        {
            const OrderInfo* info = &order;
            cJSON* item = cJSON_CreateObject();
            cJSON_AddItemToArray(orders, item);
            cJSON_AddStringToObject(item, "code", code.c_str());
            cJSON_AddStringToObject(item, "name", info->name.c_str());
            AddText(item, "group", info->group);
            AddText(item, "warning", info->warning);
            if (info->lifetimeSeconds > 0)
            {
                cJSON_AddNumberToObject(item, "lifetime", info->lifetimeSeconds);
            }
            if (info->resend)
            {
                cJSON_AddTrueToObject(item, "resend");
            }
            AddText(item, "about", info->about);
            cJSON* parameters = cJSON_AddArrayToObject(item, "parameters");
            for (const Parameter& parameter : info->parameters)
            {
                cJSON* field = cJSON_CreateObject();
                cJSON_AddItemToArray(parameters, field);
                cJSON_AddStringToObject(field, "code", parameter.code.c_str());
                cJSON_AddStringToObject(field, "kind", parameter.kind.c_str());
                AddText(field, "name", parameter.name);
                if (!parameter.required)
                {
                    cJSON_AddFalseToObject(field, "required");
                }
                if (parameter.min)
                {
                    cJSON_AddNumberToObject(field, "min", *parameter.min);
                }
                if (parameter.max)
                {
                    cJSON_AddNumberToObject(field, "max", *parameter.max);
                }
                AddText(field, "unit", parameter.unit);
                AddText(field, "from", parameter.from);
                if (parameter.confidential)
                {
                    cJSON_AddTrueToObject(field, "confidential");
                }
                AddChoices(field, parameter.choices);
            }
        }

    } // namespace

    bool IsGoodAbout(const std::string& about)
    {
        // Les blancs du début et de la fin ne comptent pas.
        const size_t first = about.find_first_not_of(" \t");
        if (first == std::string::npos)
        {
            return false;
        }
        const std::string text = about.substr(first, about.find_last_not_of(" \t") - first + 1);
        size_t characters = 0;
        for (size_t at = 0, length = 0; at < text.size(); at += length)
        {
            const char32_t c = ReadUtf8(text, at, length);
            if (c == 0 || IsHidden(c) || ++characters > kMaxAbout)
            {
                return false;
            }
        }
        // Balises, accolades, adresses web et de courrier.
        if (text.find_first_of("<>{}[]`\\@") != std::string::npos || text.find("://") != std::string::npos)
        {
            return false;
        }
        for (size_t dot = text.find('.'); dot != std::string::npos; dot = text.find('.', dot + 1))
        {
            const bool www = dot >= 3 && std::tolower(static_cast<unsigned char>(text[dot - 3])) == 'w' &&
                             std::tolower(static_cast<unsigned char>(text[dot - 2])) == 'w' &&
                             std::tolower(static_cast<unsigned char>(text[dot - 1])) == 'w';
            const char before = dot > 0 ? text[dot - 1] : ' ';
            const bool name = std::isalnum(static_cast<unsigned char>(before)) != 0 || before == '-';
            if (www || (name && dot + 2 < text.size() && IsLetter(text[dot + 1]) && IsLetter(text[dot + 2])))
            {
                return false;
            }
        }
        return true;
    }

    bool IsKnownCategory(const std::string& category)
    {
        static constexpr const char* known[] = {
            Category::Sensor, Category::Motion, Category::Contact, Category::Camera, Category::Light,
            Category::Plug, Category::Switch, Category::Climate, Category::Meter, Category::Display,
            Category::Watch, Category::Radio, Category::Speaker, Category::Gateway, Category::Other,
        };
        return std::any_of(std::begin(known), std::end(known), [&](const char* code) { return category == code; });
    }

    std::vector<std::string> ContractWarnings(const Contract& contract, const std::string& written)
    {
        std::vector<std::string> warnings;
        if (!contract.category.empty() && !IsKnownCategory(contract.category))
        {
            // Pas une faute pour Kiwibi : une catégorie plus récente que ce composant est acceptée.
            warnings.push_back("categorie « " + contract.category + " » inconnue de ce composant : Kiwibi l'ignorera s'il ne la connait pas non plus");
        }
        const auto check = [&](const std::string& code, const std::string& about) {
            if (!about.empty() && !IsGoodAbout(about))
            {
                warnings.push_back("description de « " + code + " » ecartee : une ligne de 120 caracteres, sans adresse ni balise");
            }
        };
        for (const MeasureInfo& measure : contract.measures)
        {
            check(measure.code, measure.about);
        }
        for (const EventInfo& event : contract.events)
        {
            check(event.code, event.about);
        }
        for (const auto& [code, info] : contract.orders)
        {
            if (info)
            {
                check(code, info->about);
            }
        }
        if (contract.kinds.size() > kMaxKinds)
        {
            warnings.push_back(std::to_string(contract.kinds.size()) + " sortes d'elements : Kiwibi refusera le contrat (" +
                               std::to_string(kMaxKinds) + " au plus)");
        }
        for (const ElementKindInfo& kind : contract.kinds)
        {
            if (!IsCode(kind.kind))
            {
                warnings.push_back("sorte « " + kind.kind + " » : minuscules, chiffres et « _ » seulement, Kiwibi refusera le contrat");
            }
            if (kind.orders.size() > kMaxKindOrders)
            {
                warnings.push_back("sorte « " + kind.kind + " » : " + std::to_string(kind.orders.size()) +
                                   " ordres, Kiwibi refusera le contrat (" + std::to_string(kMaxKindOrders) + " au plus)");
            }
            if (kind.states.size() > kMaxKindStates)
            {
                warnings.push_back("sorte « " + kind.kind + " » : " + std::to_string(kind.states.size()) +
                                   " etats, Kiwibi refusera le contrat (" + std::to_string(kMaxKindStates) + " au plus)");
            }
            for (const ElementStateInfo& state : kind.states)
            {
                if (!IsCode(state.value.code) || state.name.empty())
                {
                    warnings.push_back("etat « " + kind.kind + "." + state.value.code + " » : code invalide ou nom absent, Kiwibi refusera le contrat");
                }
            }
            for (const auto& [code, info] : kind.orders)
            {
                check(kind.kind + "." + code, info.about);
            }
        }
        if (!contract.language.empty() && !IsLanguage(contract.language))
        {
            warnings.push_back("langue « " + contract.language + " » : deux lettres minuscules (« en »), Kiwibi lira du francais");
        }
        const std::vector<std::string> keys = TextKeys(contract);
        const std::string own = contract.language.empty() ? "fr" : contract.language;
        for (const auto& [language, list] : contract.texts)
        {
            if (!IsLanguage(language) || language == own)
            {
                warnings.push_back("traductions « " + language + " » ecartees : une autre langue que celle de la carte, en deux lettres");
                continue;
            }
            for (const auto& [key, text] : list)
            {
                if (std::find(keys.begin(), keys.end(), key) == keys.end())
                {
                    warnings.push_back("traduction « " + language + " » de « " + key + " » ecartee : aucun texte de ce nom");
                }
                else if (key.rfind("about:", 0) == 0 && !IsGoodAbout(text))
                {
                    warnings.push_back("traduction « " + language + " » de « " + key + " » ecartee : une ligne de 120 caracteres, sans adresse ni balise");
                }
            }
        }
        if (written.size() > kMaxContractBytes)
        {
            warnings.push_back("contrat de " + std::to_string(written.size()) + " octets : Kiwibi le refusera (16 Ko au plus)");
        }
        return warnings;
    }

    bool IsElementId(const std::string& id)
    {
        if (id.empty() || id.size() > 40)
        {
            return false;
        }
        for (const char c : id)
        {
            if (!std::islower(static_cast<unsigned char>(c)) && !std::isdigit(static_cast<unsigned char>(c)) && c != '_')
            {
                return false;
            }
        }
        return true;
    }

    std::string WriteElements(const std::vector<Element>& elements, std::string* problem)
    {
        const auto refuse = [&](std::string why) {
            if (problem != nullptr)
            {
                *problem = std::move(why);
            }
            return std::string();
        };
        if (elements.size() > kMaxElements)
        {
            return refuse(std::to_string(elements.size()) + " elements : " + std::to_string(kMaxElements) + " au plus");
        }
        const Json json(cJSON_CreateArray());
        std::vector<std::string> seen;
        for (const Element& element : elements)
        {
            if (!IsElementId(element.id))
            {
                return refuse("identifiant « " + element.id + " » : minuscules, chiffres et « _ », 40 au plus");
            }
            if (std::find(seen.begin(), seen.end(), element.id) != seen.end())
            {
                return refuse("identifiant « " + element.id + " » en double");
            }
            if (!IsCode(element.kind))
            {
                return refuse("sorte « " + element.kind + " » de « " + element.id + " » invalide");
            }
            seen.push_back(element.id);
            cJSON* item = cJSON_CreateObject();
            cJSON_AddItemToArray(json.get(), item);
            cJSON_AddStringToObject(item, "id", element.id.c_str());
            cJSON_AddStringToObject(item, "kind", element.kind.c_str());
            cJSON_AddStringToObject(item, "name", element.name.c_str());
            if (element.reachable)
            {
                cJSON_AddBoolToObject(item, "reachable", *element.reachable);
            }
            if (!element.state.empty())
            {
                AddFields(item, "state", element.state);
            }
            if (element.orders)
            {
                cJSON* orders = cJSON_AddArrayToObject(item, "orders");
                for (const std::string& code : *element.orders)
                {
                    cJSON_AddItemToArray(orders, cJSON_CreateString(code.c_str()));
                }
            }
            AddText(item, "maker", element.maker);
            AddText(item, "model", element.model);
        }
        std::string written = Write(json);
        if (written.size() > kMaxElementsBytes)
        {
            return refuse("liste de " + std::to_string(written.size()) + " octets : 16 Ko au plus");
        }
        return written;
    }

    std::optional<std::pair<std::string, std::string>> SplitElementOrder(const std::string& type)
    {
        const size_t dot = type.find('.');
        if (dot == std::string::npos || type.find('.', dot + 1) != std::string::npos)
        {
            return std::nullopt;
        }
        std::string kind = type.substr(0, dot);
        std::string code = type.substr(dot + 1);
        if (!IsCode(kind) || !IsCode(code))
        {
            return std::nullopt;
        }
        return std::make_pair(std::move(kind), std::move(code));
    }

    std::string WriteDate(int64_t seconds)
    {
        const time_t time = static_cast<time_t>(seconds);
        tm utc = {};
        gmtime_r(&time, &utc);
        char text[32];
        strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%SZ", &utc);
        return text;
    }

    int64_t ReadDate(const std::string& text)
    {
        int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0, read = 0;
        if (std::sscanf(text.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d%n", &year, &month, &day, &hour, &minute, &second, &read) != 6 ||
            year < 1970 || month < 1 || month > 12 || day < 1 || day > 31)
        {
            return 0;
        }

        // Les fractions de seconde ne comptent pas. Seule l'heure universelle est acceptée.
        size_t end = static_cast<size_t>(read);
        while (end < text.size() && (text[end] == '.' || std::isdigit(static_cast<unsigned char>(text[end]))))
        {
            end++;
        }
        const std::string zone = text.substr(end);
        if (zone != "Z" && zone != "+00:00")
        {
            return 0;
        }
        return DaysSince1970(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
    }

} // namespace kiwibi
