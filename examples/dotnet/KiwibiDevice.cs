// Relie un programme .NET à Kiwibi.
// Connects a .NET program to Kiwibi.
//
// Le même protocole que le composant ESP-IDF, décrit dans le README du dépôt : MQTT chiffré (TLS),
// et chaque message chiffré une seconde fois avec le secret de la carte (AES-256-GCM).
// The same protocol as the ESP-IDF component, described in the repository README: MQTT over TLS,
// and each message encrypted a second time with the board's secret (AES-256-GCM).
using System.Buffers;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using MQTTnet;
using MQTTnet.Adapter;
using MQTTnet.Protocol;

namespace Kiwibi;

/// <summary>À lever dans la fonction d'un ordre : la raison est montrée à l'utilisateur. / Throw it from a command handler: the reason is shown to the user.</summary>
public sealed class RefusedException(string reason) : Exception(reason);

/// <summary>
/// Les clés des textes à traduire (<see cref="KiwibiDevice.Translate"/>). Kiwibi laisse de côté une clé qui ne désigne aucun texte.
/// / The keys of the texts to translate. Kiwibi ignores a key that names no text.
/// </summary>
public static class Key
{
    public const string Name = "name";
    public static string Signal(string code) => $"signal:{code}";
    public static string About(string code) => $"about:signal:{code}";
    /// <summary>« light.on » pour l'ordre d'un élément. / "light.on" for an element's command.</summary>
    public static string Order(string code) => $"order:{code}";
    public static string OrderAbout(string code) => $"about:order:{code}";
    public static string Warning(string order) => $"warning:{order}";
    public static string Parameter(string order, string parameter) => $"parameter:{order}:{parameter}";
    public static string Choice(string order, string parameter, string choice) => $"choice:{order}:{parameter}:{choice}";
    public static string Group(string name) => $"group:{name}";
    public static string Kind(string kind) => $"kind:{kind}";
}

/// <summary>Le rôle principal de la carte, pour son icône : une seule par carte. / The board's main role, for its icon: one per board.</summary>
public static class Category
{
    public const string Sensor = "sensor", Motion = "motion", Contact = "contact", Camera = "camera", Light = "light",
        Plug = "plug", Switch = "switch", Climate = "climate", Meter = "meter", Display = "display", Watch = "watch",
        Radio = "radio", Speaker = "speaker", Gateway = "gateway", Other = "other";

    /// <summary>Celles que connaît cette version. / Those this version knows.</summary>
    public static readonly IReadOnlySet<string> Known = new HashSet<string>
        { Sensor, Motion, Contact, Camera, Light, Plug, Switch, Climate, Meter, Display, Watch, Radio, Speaker, Gateway, Other };
}

/// <summary>Mesures communes : Kiwibi en connaît le nom et l'unité, rien à décrire. / Shared measures: nothing to describe.</summary>
public static class Measure
{
    public const string Temperature = "temperature", Humidity = "humidity", Pressure = "pressure", Light = "light", Sound = "sound",
        GasLevel = "gas_level", GasResistance = "gas_resistance", ChipTemperature = "chip_temperature", StorageFree = "storage_free",
        Battery = "battery", BatteryVoltage = "battery_voltage";
}

/// <summary>Événements communs. / Shared events.</summary>
public static class Event
{
    public const string Motion = "motion", Person = "person", Snapshot = "snapshot", Moved = "moved", WindowOpen = "window_open",
        AirPoor = "air_poor", GasAlarm = "gas_alarm";
}

public sealed record Choice(string Code, string Name);

/// <summary>Une donnée à fournir avec un ordre. / A value to provide with a command.</summary>
public sealed record Parameter(string Code, string Kind)
{
    /// <summary>Vide : le nom de l'ordre. / Empty: the command's name.</summary>
    public string? Name { get; init; }
    public bool? Required { get; init; }
    public double? Min { get; init; }
    public double? Max { get; init; }
    public string? Unit { get; init; }
    public Choice[]? Choices { get; init; }
    public string? From { get; init; }
    /// <summary>La valeur envoyée ne va à aucun service d'IA : <c>Parameter.Number(…) with { Confidential = true }</c>. / The value goes to no AI service.</summary>
    public bool? Confidential { get; init; }

    public static Parameter Text(string code, int? maxLength = null) => new(code, "text") { Max = maxLength };
    public static Parameter Number(string code, double min, double max, string? unit = null) => new(code, "number") { Min = min, Max = max, Unit = unit };
    /// <summary>« on » ou « off ».</summary>
    public static Parameter Switch(string code) => new(code, "switch");
    /// <summary>20 choix au plus. / 20 choices at most.</summary>
    public static Parameter Choose(string code, params Choice[] choices) => new(code, "choice") { Choices = choices };
    /// <summary>Les choix sont ceux que la carte annonce dans un réglage, un par ligne. / Choices are published by the board in a setting, one per line.</summary>
    public static Parameter ChooseFrom(string code, string setting) => new(code, "text") { From = setting };
    /// <summary>« 07:30 ».</summary>
    public static Parameter Time(string code) => new(code, "time");
    /// <summary>« 12345 » : du lundi (1) au vendredi (5). / Monday (1) to Friday (5).</summary>
    public static Parameter Days(string code) => new(code, "days");

    public Parameter Optional() => this with { Required = false };
    public Parameter Named(string name) => this with { Name = name };
}

/// <summary>La description d'un ordre : Kiwibi n'a pas besoin de le connaître d'avance. / A command's description: Kiwibi needs no prior knowledge of it.</summary>
public sealed record OrderInfo(string Name, params Parameter[] Parameters)
{
    /// <summary>Les ordres d'un même groupe sont montrés ensemble. / Commands of a group are shown together.</summary>
    public string? Group { get; init; }
    /// <summary>À confirmer avant l'envoi. / To confirm before sending.</summary>
    public string? Warning { get; init; }
    /// <summary>En secondes ; 30 par défaut. / In seconds; 30 by default.</summary>
    public int? Lifetime { get; init; }
    /// <summary>Resté sans réponse, peut-il être renvoyé au retour de la carte ? / May it be sent again when the board comes back?</summary>
    public bool Resend { get; init; }
    /// <summary>Ce que fait l'ordre, en une phrase (120 caractères, sans adresse ni balise). / What the command does, in one sentence.</summary>
    public string? About { get; init; }
}

public sealed class KiwibiDevice : IAsyncDisposable
{
    private const int KeyLength = 64;      // la clé : le mot de passe MQTT, puis le secret
    private const int MaxWaiting = 60;     // envois gardés en mémoire pendant une coupure
    private const int MaxContractBytes = 16 * 1024;
    /// <summary>Celle du dépôt, envoyée à Kiwibi avec celle du programme. / The repository's, sent along with the program's.</summary>
    public const string SdkVersion = "0.10.0";
    private static readonly TimeSpan ResendAfter = TimeSpan.FromSeconds(60);
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web) { DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull };

    private readonly IMqttClient _client = new MqttClientFactory().CreateMqttClient();
    private readonly MqttClientOptions _options;
    private readonly byte[] _secret;
    private readonly string _prefix;
    private readonly string _version;
    private readonly Lock _lock = new();
    private readonly Dictionary<string, (Action<IReadOnlyDictionary<string, string>> Handler, OrderInfo? Info)> _handlers = [];
    private readonly List<object> _measures = [], _events = [];
    private readonly Dictionary<string, string> _state = [];
    private readonly Dictionary<string, Waiting> _waiting = [];
    private readonly Dictionary<string, object> _executed = [];
    private readonly CancellationTokenSource _stop = new();
    private object? _contract;
    private readonly Dictionary<string, Dictionary<string, string>> _texts = [];
    private Task? _loop;

    private sealed record Waiting(string Kind, object Message) { public DateTimeOffset SentAt { get; set; } }

    /// <param name="connectionCode">Le texte donné par Kiwibi à la création de l'appareil. IL CONTIENT UNE CLÉ : ne l'écrivez ni dans un
    /// journal, ni dans un dépôt. / The text given by Kiwibi when the device is created. IT HOLDS A KEY: never log or commit it.</param>
    public KiwibiDevice(string connectionCode, string version = "1.0.0")
    {
        var parts = connectionCode.Trim().Split('#', 2);
        if (!Uri.TryCreate(parts[0], UriKind.Absolute, out var url) || url.Scheme != "mqtts" || url.Port <= 0
            || url.UserInfo.Split(':', 2) is not [{ Length: > 0 } id, { Length: KeyLength } key])
            throw new ArgumentException("code de connexion incorrect ou incomplet / wrong or incomplete connection code");

        _version = version;
        _prefix = $"{url.AbsolutePath.Trim('/')}/v1/{id}/";
        // Le secret n'est jamais envoyé : son empreinte est la clé de chiffrement.
        _secret = SHA256.HashData(Encoding.UTF8.GetBytes(key[(KeyLength / 2)..]));
        var authority = parts.Length == 2 ? X509CertificateLoader.LoadCertificate(Convert.FromBase64String(parts[1])) : null;

        _options = new MqttClientOptionsBuilder()
            .WithTcpServer(url.Host, url.Port)
            .WithClientId(id)
            .WithCredentials(id, key[..(KeyLength / 2)])
            .WithKeepAlivePeriod(TimeSpan.FromSeconds(30))
            .WithTlsOptions(tls =>
            {
                tls.UseTls();
                // Cette autorité n'a signé qu'un certificat, celui de ce serveur : le reconnaître suffit.
                if (authority is not null) tls.WithCertificateValidationHandler(context => IsSignedBy(authority, context.Certificate));
            })
            // Publié par le serveur lui-même si le programme disparaît sans prévenir.
            .WithWillTopic(_prefix + "status")
            .WithWillPayload(Close("status", new { online = false }))
            .WithWillRetain()
            .WithWillQualityOfServiceLevel(MqttQualityOfServiceLevel.AtLeastOnce)
            .Build();
        _client.ApplicationMessageReceivedAsync += OnMessageAsync;
    }

    public bool IsConnected => _client.IsConnected;

    // --- Avant StartAsync : ce que la carte sait faire / Before StartAsync: what the board can do ---

    /// <summary>Le modèle de la carte. C'est cet appel qui fait publier le contrat. / The board's model. This call is what makes the contract published.</summary>
    /// <param name="category">Son rôle principal, pour l'icône (<see cref="Category"/>) ; sans, Kiwibi le devine. / Its main role, for the icon; without it, Kiwibi guesses.</param>
    /// <param name="language">La langue de ses textes, « fr » par défaut. / The language of its texts, "fr" by default.</param>
    public void Describe(string model, string name, string? maker = null, string? category = null, string? language = null)
    {
        if (category is not null && !Category.Known.Contains(category))
            Console.Error.WriteLine($"kiwibi : catégorie « {category} » inconnue de cette version, Kiwibi l'ignorera s'il ne la connaît pas non plus");
        _contract = new { contract = 1, model, name, maker, category, language };
    }

    /// <summary>Ses textes dans une autre langue (« en »), sous les clés de <see cref="Key"/>. / Its texts in another language, under <see cref="Key"/>'s keys.</summary>
    public void Translate(string language, IReadOnlyDictionary<string, string> texts)
    {
        if (!_texts.TryGetValue(language, out var kept)) _texts[language] = kept = [];
        foreach (var (key, text) in texts) kept[key] = text;
    }

    /// <param name="about">Une phrase de 120 caractères au plus, sans adresse web ni balise. / One sentence, 120 characters at most, with no web address or tag.</param>
    /// <param name="confidential">Les valeurs ne vont à aucun service d'IA, sauf si un administrateur l'accepte. / Values go to no AI service, unless an administrator allows it.</param>
    public void DescribeMeasure(string code, string name, string? unit = null, int decimals = 1, string? about = null, bool confidential = false) =>
        _measures.Add(new { code, name, unit, decimals, about, confidential = confidential ? true : (bool?)null });

    public void DescribeEvent(string code, string name, bool alert = false, string? about = null, bool confidential = false) =>
        _events.Add(new { code, name, alert = alert ? true : (bool?)null, about, confidential = confidential ? true : (bool?)null });

    /// <summary>La fonction reçoit des textes, et doit rendre la main vite. Sans description, l'ordre doit exister dans le vocabulaire commun
    /// de Kiwibi. / The handler receives texts and must return quickly. Without a description, the command must exist in Kiwibi's shared vocabulary.</summary>
    public void OnOrder(string code, Action<IReadOnlyDictionary<string, string>> handler, OrderInfo? info = null) => _handlers[code] = (handler, info);

    // --- La liaison / The link ---

    /// <summary>Se connecte, puis se reconnecte seul après chaque coupure. / Connects, then reconnects by itself after each outage.</summary>
    public async Task StartAsync()
    {
        await TryConnectAsync();
        _loop = Task.Run(async () =>
        {
            using var timer = new PeriodicTimer(TimeSpan.FromSeconds(5));
            try
            {
                while (await timer.WaitForNextTickAsync(_stop.Token))
                {
                    if (!_client.IsConnected) await TryConnectAsync();
                    else await SendWaitingAsync(everything: false);
                }
            }
            catch (OperationCanceledException) { }
        });
    }

    /// <summary>Kiwibi voit la carte partir, au lieu de constater son silence. / Kiwibi sees the board leave, instead of noticing its silence.</summary>
    public async ValueTask DisposeAsync()
    {
        await _stop.CancelAsync();
        if (_loop is not null) await _loop;
        if (_client.IsConnected)
        {
            await PublishAsync("status", new { online = false }, retain: true);
            await _client.DisconnectAsync();
        }
        _client.Dispose();
    }

    // --- Ce que la carte envoie / What the board sends ---

    /// <summary>Hors ligne, les derniers envois attendent en mémoire. / Offline, the latest messages wait in memory.</summary>
    public Task MeasureAsync(IReadOnlyDictionary<string, double> values) => KeepAsync("telemetry", id => new { id, at = Now(), values });

    public Task ReportAsync(string type, IReadOnlyDictionary<string, string>? data = null) =>
        KeepAsync("events", id => new { id, at = Now(), type, data = data ?? new Dictionary<string, string>() });

    /// <summary>L'état des réglages, montré dans Kiwibi. N'envoie rien si rien n'a changé. / The settings' state, shown in Kiwibi. Sends nothing if nothing changed.</summary>
    public Task SetStateAsync(IReadOnlyDictionary<string, string> values)
    {
        var changed = false;
        lock (_lock)
        {
            foreach (var (name, value) in values)
            {
                changed |= !_state.TryGetValue(name, out var before) || before != value;
                _state[name] = value;
            }
        }
        return changed ? PublishStatusAsync() : Task.CompletedTask;
    }

    // --- Le reste est interne / The rest is internal ---

    private static string Now() => DateTimeOffset.UtcNow.ToString("yyyy-MM-ddTHH:mm:ssZ");

    private static bool IsSignedBy(X509Certificate2 authority, X509Certificate certificate)
    {
        using var chain = new X509Chain();
        chain.ChainPolicy.TrustMode = X509ChainTrustMode.CustomRootTrust;
        chain.ChainPolicy.CustomTrustStore.Add(authority);
        chain.ChainPolicy.RevocationMode = X509RevocationMode.NoCheck;
        using var server = X509CertificateLoader.LoadCertificate(certificate.GetRawCertData());
        return chain.Build(server);
    }

    /// <summary>Chiffre. L'adresse MQTT est contrôlée aussi : un message recopié ailleurs est refusé.</summary>
    private byte[] Close(string kind, object message)
    {
        var content = JsonSerializer.SerializeToUtf8Bytes(message, Json);
        var closed = new byte[1 + 12 + content.Length + 16];
        closed[0] = 1;
        RandomNumberGenerator.Fill(closed.AsSpan(1, 12));
        using var aes = new AesGcm(_secret, 16);
        aes.Encrypt(closed.AsSpan(1, 12), content, closed.AsSpan(13, content.Length), closed.AsSpan(13 + content.Length), Encoding.UTF8.GetBytes(_prefix + kind));
        return closed;
    }

    private JsonElement? Open(string topic, ReadOnlySpan<byte> closed)
    {
        if (closed.Length < 29 || closed[0] != 1) return null;
        var content = new byte[closed.Length - 29];
        try
        {
            using var aes = new AesGcm(_secret, 16);
            aes.Decrypt(closed.Slice(1, 12), closed[13..^16], closed[^16..], content, Encoding.UTF8.GetBytes(topic));
            return JsonSerializer.Deserialize<JsonElement>(content);
        }
        catch (Exception error) when (error is CryptographicException or JsonException) { return null; }   // pas pour cette carte, ou illisible
    }

    private async Task PublishAsync(string kind, object message, bool retain = false)
    {
        if (!_client.IsConnected) return;
        try
        {
            await _client.PublishAsync(new MqttApplicationMessageBuilder().WithTopic(_prefix + kind).WithPayload(Close(kind, message))
                .WithQualityOfServiceLevel(MqttQualityOfServiceLevel.AtLeastOnce).WithRetainFlag(retain).Build());
        }
        catch (Exception) when (!_client.IsConnected) { }   // la coupure est arrivée pendant l'envoi : ce qui doit l'être sera renvoyé
    }

    /// <summary>Pourquoi la dernière connexion a échoué, jusqu'à la liaison réussie suivante (en mémoire seulement).
    /// Why the last connection failed, until the next successful one (in memory only).</summary>
    public ConnectionError? LastError { get; private set; }

    /// <param name="Code">« dns », « tls », « mqtt_refused » ou « mqtt_unreachable ».</param>
    /// <param name="At">La dernière fois, en secondes Unix. / The last time, in Unix seconds.</param>
    public sealed record ConnectionError(string Code, int Count, long At);

    private void NoteError(Exception error)
    {
        var code = "mqtt_unreachable";
        for (var cause = error; cause is not null; cause = cause.InnerException)
        {
            if (cause is MqttConnectingFailedException)   // le serveur MQTT a répondu : il refuse la clé / the MQTT server refuses the key
                code = "mqtt_refused";
            else if (cause is System.Net.Sockets.SocketException { SocketErrorCode: System.Net.Sockets.SocketError.HostNotFound or System.Net.Sockets.SocketError.NoData })
                code = "dns";
            else if (cause is System.Security.Authentication.AuthenticationException)
                code = "tls";
            else continue;
            break;
        }
        NoteError(code);
    }

    private void NoteError(string code) =>
        LastError = new ConnectionError(code, LastError?.Code == code ? LastError.Count + 1 : 1, DateTimeOffset.UtcNow.ToUnixTimeSeconds());

    /// <param name="lastError">Seulement dans le premier état d'une liaison. / Only in the first status of a connection.</param>
    private Task PublishStatusAsync(ConnectionError? lastError = null)
    {
        Dictionary<string, string> state;
        lock (_lock) state = new(_state);
        return PublishAsync("status", new
        {
            online = true, version = _version, sdk = SdkVersion, capabilities = _handlers.Keys, state, contract = _contract is null ? (int?)null : 1,
            health = lastError is null ? null : new { last_error = lastError },
        }, retain: true);
    }

    private Task PublishContractAsync()
    {
        if (_contract is null) return Task.CompletedTask;
        var contract = JsonSerializer.SerializeToNode(_contract, Json)!.AsObject();
        contract["measures"] = JsonSerializer.SerializeToNode(_measures, Json);
        contract["events"] = JsonSerializer.SerializeToNode(_events, Json);
        contract["orders"] = JsonSerializer.SerializeToNode(_handlers.Select(order => order.Value.Info is not { } info ? (object)order.Key : new
        {
            code = order.Key, name = info.Name, group = info.Group, warning = info.Warning, lifetime = info.Lifetime,
            resend = info.Resend ? true : (bool?)null, about = info.About, parameters = info.Parameters,
        }), Json);
        if (_texts.Count > 0) contract["texts"] = JsonSerializer.SerializeToNode(_texts, Json);
        var size = Encoding.UTF8.GetByteCount(contract.ToJsonString(Json));
        if (size > MaxContractBytes)
        {
            // Il serait refusé en entier. / It would be refused as a whole.
            Console.Error.WriteLine($"kiwibi : contrat de {size} octets, Kiwibi le refusera (16 Ko au plus)");
            return Task.CompletedTask;
        }
        return PublishAsync("contract", contract, retain: true);
    }

    private async Task TryConnectAsync()
    {
        try
        {
            var result = await _client.ConnectAsync(_options, _stop.Token);
            if (result.ResultCode != MqttClientConnectResultCode.Success)
            {
                NoteError("mqtt_refused");
                return;
            }
            var lastError = LastError;
            LastError = null;
            await _client.SubscribeAsync(new MqttClientSubscribeOptionsBuilder()
                .WithTopicFilter(_prefix + "acks/+", MqttQualityOfServiceLevel.AtLeastOnce)
                .WithTopicFilter(_prefix + "commands/+", MqttQualityOfServiceLevel.AtLeastOnce).Build(), _stop.Token);
            await PublishContractAsync();   // avant l'état : Kiwibi sait ainsi nommer ce que l'état annonce
            await PublishStatusAsync(lastError);
            await SendWaitingAsync(everything: true);
        }
        catch (Exception error) when (error is not OperationCanceledException)
        {
            // Serveur injoignable : nouvel essai au prochain tour. / Unreachable: another try on the next round.
            if (!_client.IsConnected) NoteError(error);
        }
    }

    private Task KeepAsync(string kind, Func<string, object> write)
    {
        var id = Convert.ToHexStringLower(RandomNumberGenerator.GetBytes(16));
        lock (_lock)
        {
            if (_waiting.Count >= MaxWaiting) _waiting.Remove(_waiting.Keys.First());   // le plus ancien est perdu
            _waiting[id] = new(kind, write(id));
        }
        return SendWaitingAsync(everything: false);
    }

    /// <summary>Un envoi reçu deux fois ne compte qu'une fois : il garde son identifiant.</summary>
    private async Task SendWaitingAsync(bool everything)
    {
        if (!_client.IsConnected) return;
        Waiting[] due;
        var now = DateTimeOffset.UtcNow;
        lock (_lock)
        {
            due = [.. _waiting.Values.Where(waiting => everything || now - waiting.SentAt > ResendAfter)];
            foreach (var waiting in due) waiting.SentAt = now;
        }
        foreach (var waiting in due) await PublishAsync(waiting.Kind, waiting.Message);
    }

    private async Task OnMessageAsync(MqttApplicationMessageReceivedEventArgs received)
    {
        var topic = received.ApplicationMessage.Topic;
        if (!topic.StartsWith(_prefix) || topic[_prefix.Length..].Split('/') is not [var kind, { Length: > 0 } id]) return;
        if (Open(topic, received.ApplicationMessage.Payload.ToArray()) is not { } message) return;

        if (kind == "acks") lock (_lock) _waiting.Remove(id);   // rangé ou refusé, l'envoi n'a plus à être renvoyé
        else if (kind == "commands") await ExecuteAsync(id, message);
    }

    private async Task ExecuteAsync(string id, JsonElement order)
    {
        if (!_executed.TryGetValue(id, out var reply))   // déjà exécuté : on répond de nouveau, sans recommencer
        {
            // Une lampe ne doit pas s'allumer une heure après la demande.
            if (order.TryGetProperty("expiresAt", out var expires) && expires.TryGetDateTimeOffset(out var limit) && limit < DateTimeOffset.UtcNow) return;
            var data = order.TryGetProperty("data", out var fields) && fields.ValueKind == JsonValueKind.Object
                ? fields.EnumerateObject().ToDictionary(field => field.Name, field => field.Value.ToString())
                : [];
            try
            {
                if (!order.TryGetProperty("type", out var type) || !_handlers.TryGetValue(type.GetString() ?? "", out var known))
                    throw new RefusedException("ordre inconnu de cette carte / unknown command");
                known.Handler(data);
                reply = new { status = "done" };
            }
            catch (RefusedException refusal) { reply = new { status = "failed", error = refusal.Message }; }
            _executed[id] = reply;
            if (_executed.Count > 16) _executed.Remove(_executed.Keys.First());
        }
        await PublishAsync("replies/" + id, reply);
    }
}
