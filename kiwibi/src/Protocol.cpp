#include "kiwibi/Protocol.h"

#include "kiwibi/Contract.h"

#include <cctype>
#include <cmath>
#include <cstdio>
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

    std::string WriteStatus(const std::string& version, const std::vector<std::string>& capabilities, const Fields& state,
                            bool described)
    {
        const Json json(cJSON_CreateObject());
        cJSON_AddBoolToObject(json.get(), "online", true);
        cJSON_AddStringToObject(json.get(), "version", version.c_str());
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

        cJSON* measures = cJSON_AddArrayToObject(json.get(), "measures");
        for (const MeasureInfo& measure : contract.measures)
        {
            cJSON* item = cJSON_CreateObject();
            cJSON_AddItemToArray(measures, item);
            cJSON_AddStringToObject(item, "code", measure.code.c_str());
            cJSON_AddStringToObject(item, "name", measure.name.c_str());
            AddText(item, "unit", measure.unit);
            cJSON_AddNumberToObject(item, "decimals", measure.decimals);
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
        }

        cJSON* orders = cJSON_AddArrayToObject(json.get(), "orders");
        for (const auto& [code, info] : contract.orders)
        {
            if (!info)
            {
                cJSON_AddItemToArray(orders, cJSON_CreateString(code.c_str()));
                continue;
            }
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
                if (!parameter.choices.empty())
                {
                    cJSON* choices = cJSON_AddArrayToObject(field, "choices");
                    for (const Choice& choice : parameter.choices)
                    {
                        cJSON* option = cJSON_CreateObject();
                        cJSON_AddItemToArray(choices, option);
                        cJSON_AddStringToObject(option, "code", choice.code.c_str());
                        cJSON_AddStringToObject(option, "name", choice.name.c_str());
                    }
                }
            }
        }
        return Write(json);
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
