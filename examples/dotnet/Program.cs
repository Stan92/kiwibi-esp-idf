// Une lampe qui se décrit elle-même à Kiwibi : rien n'est à ajouter à son catalogue.
// A lamp that describes itself to Kiwibi: nothing has to be added to its catalogue.
//
//     KIWIBI_CODE="mqtts://…" dotnet run
//
// Le code de connexion est donné par Kiwibi à la création de l'appareil. Il contient une clé :
// il vient ici d'une variable d'environnement, pas du programme.
// The connection code is given by Kiwibi when the device is created. It holds a key, so it
// comes from an environment variable here, not from the program.
using Kiwibi;

var code = Environment.GetEnvironmentVariable("KIWIBI_CODE") ?? throw new InvalidOperationException("KIWIBI_CODE ?");
var interval = TimeSpan.FromSeconds(double.Parse(Environment.GetEnvironmentVariable("KIWIBI_INTERVAL") ?? "60"));
var lamp = new Dictionary<string, string> { ["glow_level"] = "50", ["mood"] = "warm" };

await using var device = new KiwibiDevice(code, version: "1.0.0");

// Un réglage : la carte le retient, puis annonce sa nouvelle valeur.
// A setting: the board keeps it, then publishes its new value.
Action<IReadOnlyDictionary<string, string>> Setting(string name) => data =>
{
    if (!data.TryGetValue("value", out var value)) throw new RefusedException("valeur absente / missing value");
    lamp[name] = value;
    Console.WriteLine($"{name} = {value}");
    _ = device.SetStateAsync(lamp);
};

device.Describe("desk_lamp", "Lampe de bureau", maker: "Atelier", category: Category.Light);
device.DescribeMeasure("glow", "Éclat", unit: "lm", decimals: 0, about: "Lumière émise par la lampe, mesurée par son capteur.");
device.DescribeEvent("knocked", "Lampe renversée", alert: true);
device.OnOrder("glow_level", Setting("glow_level"), new("Intensité", Parameter.Number("value", 1, 100, "%")) { Group = "Lumière", Resend = true });
device.OnOrder("mood", Setting("mood"), new("Ambiance", Parameter.Choose("value", new("warm", "Chaude"), new("cold", "Froide"))) { Group = "Lumière" });
device.OnOrder("blink", _ => Console.WriteLine("la lampe clignote / the lamp blinks"), new("Clignoter") { Group = "Lumière", Warning = "La lampe va clignoter.", About = "Trois éclats brefs, pour retrouver la lampe." });
await device.SetStateAsync(lamp);// Ses textes en anglais : chaque personne les voit dans sa langue. / Its texts in English: everyone sees them in their language.
device.Translate("en", new Dictionary<string, string>
{
    [Key.Name] = "Desk lamp", [Key.Signal("glow")] = "Glow", [Key.About("glow")] = "Light given out by the lamp, measured by its sensor.",
    [Key.Signal("knocked")] = "Lamp knocked over", [Key.Group("Lumière")] = "Light", [Key.Order("glow_level")] = "Brightness",
    [Key.Order("mood")] = "Mood", [Key.Choice("mood", "value", "warm")] = "Warm", [Key.Choice("mood", "value", "cold")] = "Cold",
    [Key.Order("blink")] = "Blink", [Key.Warning("blink")] = "The lamp will blink.",
    [Key.OrderAbout("blink")] = "Three short flashes, to find the lamp.",
});

await device.StartAsync();

using var stop = new CancellationTokenSource();
Console.CancelKeyPress += (_, pressed) => { pressed.Cancel = true; stop.Cancel(); };
try
{
    while (true)
    {
        // « temperature » appartient au vocabulaire commun de Kiwibi : elle n'a pas à être décrite.
        // "temperature" belongs to Kiwibi's shared vocabulary: no need to describe it.
        await device.MeasureAsync(new Dictionary<string, double> { ["glow"] = 400 + Random.Shared.Next(40), [Measure.Temperature] = 21.5 });
        await Task.Delay(interval, stop.Token);
    }
}
catch (OperationCanceledException) { }
