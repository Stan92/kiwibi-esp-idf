// Une lampe et un réglage commandés depuis Kiwibi, et deux mesures envoyées chaque minute.
// A lamp and a setting controlled from Kiwibi, and two measurements sent every minute.
#include <cstdlib>
#include <string>

#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "kiwibi/Client.h"
#include "nvs_flash.h"
#include "protocol_examples_common.h"

static const char* const TAG = "example";
static const gpio_num_t kLed = static_cast<gpio_num_t>(CONFIG_KIWIBI_LED_GPIO);
static kiwibi::Client client;

static void DeclareOrders()
{
    // La carte se décrit elle-même : Kiwibi n'a rien à connaître d'avance.
    // The board describes itself: Kiwibi needs no prior knowledge of it.
    client.Describe("example_lamp", "Example lamp", "kiwibi-esp-idf");
    client.SetCategory(kiwibi::Category::Light);   // its icon in Kiwibi

    // Un ordre et sa description. / A command and its description.
    client.OnOrder("lamp", {"Lamp", {kiwibi::Switch("value")}, "Light"}, [](const kiwibi::Fields& data) {
        const auto value = data.find("value");
        if (value == data.end())
        {
            return kiwibi::Refused("missing value");   // la raison est montrée à l'utilisateur / shown to the user
        }
        gpio_set_level(kLed, value->second == "on");
        client.SetState({{"lamp", value->second}});
        return kiwibi::Done();
    });

    // Un réglage : un ordre dont la carte annonce la valeur. Kiwibi montre un curseur de 0 à 100 %.
    // A setting: a command whose current value is reported by the board. Kiwibi shows a 0 to 100 % slider.
    client.OnOrder("lamp_level", {"Level", {kiwibi::Number("value", 0, 100, "%")}, "Light"}, [](const kiwibi::Fields& data) {
        const auto value = data.find("value");
        if (value == data.end())
        {
            return kiwibi::Refused("missing value");
        }
        ESP_LOGI(TAG, "level: %d", atoi(value->second.c_str()));
        client.SetState({{"lamp_level", value->second}});
        return kiwibi::Done();
    });

    // Une mesure propre à cette carte. « temperature », elle, appartient au vocabulaire commun de Kiwibi.
    // A measurement of this board's own. "temperature" belongs to Kiwibi's shared vocabulary.
    client.DescribeMeasure({"free_memory", "Free memory", "kB", 0, "Heap still free on the board."});

    // Ses textes sont en anglais ; leur traduction en français. Chaque personne les voit dans sa langue.
    // Its texts are in English; their French translation. Everyone sees them in their own language.
    namespace Key = kiwibi::Key;
    client.SetLanguage("en");
    client.Translate("fr", {{Key::Name(), "Lampe d'exemple"}, {Key::Group("Light"), "Lumière"}, {Key::Order("lamp"), "Lampe"},
                            {Key::Order("lamp_level"), "Intensité"}, {Key::Signal("free_memory"), "Mémoire libre"},
                            {Key::About("free_memory"), "Mémoire de travail encore libre sur la carte."}});
}

extern "C" void app_main()
{
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    // Avant le Wi-Fi : Kiwibi saura pourquoi la carte n'a pas pu le joindre.
    // Before Wi-Fi: Kiwibi will know why the board could not reach it.
    kiwibi::WatchConnection();
    if (const auto last = kiwibi::LastConnectionError())
    {
        ESP_LOGW(TAG, "Last connection error: %s (%u times)", kiwibi::CodeOf(last->error), static_cast<unsigned>(last->count));
    }
    gpio_set_direction(kLed, GPIO_MODE_OUTPUT);
    gpio_set_level(kLed, 0);

    DeclareOrders();   // avant Start / before Start
    client.SetState({{"lamp", "off"}, {"lamp_level", "50"}});

    ESP_ERROR_CHECK(example_connect());   // le Wi-Fi d'abord / Wi-Fi first

    // Sans code, la carte fonctionne sans Kiwibi. / Without a code, the board runs without Kiwibi.
    const std::string code = CONFIG_KIWIBI_CONNECTION_CODE;
    const bool linked = !code.empty() && client.Start(code, esp_app_get_description()->version);
    ESP_LOGI(TAG, "Kiwibi: %s", linked ? "on" : "off");

    while (true)
    {
        // Remplacez par votre capteur. / Replace with your sensor.
        const double temperature = 20.0 + (esp_get_free_heap_size() % 50) / 10.0;
        if (linked)
        {
            client.Measure({{kiwibi::Measure::Temperature, temperature}, {"free_memory", esp_get_free_heap_size() / 1024.0}});
        }
        vTaskDelay(pdMS_TO_TICKS(60 * 1000));
    }
}
