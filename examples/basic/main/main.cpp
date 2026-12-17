// Une lampe et un réglage commandés depuis Kiwibi, et une mesure envoyée chaque minute.
// A lamp and a setting controlled from Kiwibi, and a measurement sent every minute.
#include <cstdlib>
#include <string>

#include "driver/gpio.h"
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
    // Un ordre. Les noms et les valeurs sont ceux du catalogue de Kiwibi.
    // A command. Names and values come from the Kiwibi catalogue.
    client.OnOrder("switch", [](const kiwibi::Fields& data) {
        const auto state = data.find("state");
        if (state == data.end())
        {
            return kiwibi::Refused("missing state");   // la raison est montrée à l'utilisateur / shown to the user
        }
        gpio_set_level(kLed, state->second == "on");
        client.SetState({{"switch", state->second}});
        return kiwibi::Done();
    });

    // Un réglage : un ordre dont la carte annonce la valeur.
    // A setting: a command whose current value is reported by the board.
    client.OnOrder("volume", [](const kiwibi::Fields& data) {
        const auto value = data.find("value");
        if (value == data.end())
        {
            return kiwibi::Refused("missing value");
        }
        ESP_LOGI(TAG, "volume: %d", atoi(value->second.c_str()));
        client.SetState({{"volume", value->second}});
        return kiwibi::Done();
    });
}

extern "C" void app_main()
{
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    gpio_set_direction(kLed, GPIO_MODE_OUTPUT);
    gpio_set_level(kLed, 0);

    DeclareOrders();   // avant Start / before Start
    client.SetState({{"switch", "off"}, {"volume", "50"}});

    ESP_ERROR_CHECK(example_connect());   // le Wi-Fi d'abord / Wi-Fi first

    // Sans code, la carte fonctionne sans Kiwibi. / Without a code, the board runs without Kiwibi.
    const std::string code = CONFIG_KIWIBI_CONNECTION_CODE;
    const bool linked = !code.empty() && client.Start(code, "1.0");
    ESP_LOGI(TAG, "Kiwibi: %s", linked ? "on" : "off");

    while (true)
    {
        // Remplacez par votre capteur. / Replace with your sensor.
        const double temperature = 20.0 + (esp_get_free_heap_size() % 50) / 10.0;
        if (linked)
        {
            client.Measure({{"temperature", temperature}});
        }
        vTaskDelay(pdMS_TO_TICKS(60 * 1000));
    }
}
