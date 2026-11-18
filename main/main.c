/*
 * WiFi Extender for Seeed Studio XIAO ESP32-C6 (ESP-IDF)
 *
 * - Broadcasts its own WiFi network (AP) while connecting upstream to your
 *   home router (STA), routing traffic between the two with NAPT (NAT) so
 *   phones/laptops on the extender's network get real internet access.
 * - First boot / not configured yet: opens an unlocked setup WiFi network
 *   and a DNS-hijack + web server so any phone that joins it automatically
 *   gets the "Sign in to network" popup with a config form.
 * - After setup: same web page (reachable at the extender AP's gateway IP)
 *   becomes a status dashboard with "change settings" / "factory reset".
 * - Hold the BOOT button (GPIO9) for 3s at power-on to factory reset.
 *
 * Built on top of two official Espressif ESP-IDF examples:
 *   examples/wifi/softap_sta                      (AP+STA + NAPT router)
 *   examples/protocols/http_server/captive_portal  (DNS hijack + web server)
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "driver/gpio.h"

#include "dns_server.h"
#include "mdns.h"

#include "antenna.h"
#include "nvs_config.h"
#include "status_led.h"
#include "wifi_extender.h"
#include "web_server.h"
#include "cam_bridge.h"

static const char *TAG = "main";

#define FACTORY_RESET_BUTTON_GPIO GPIO_NUM_9  /* BOOT button on XIAO ESP32-C6 */
#define FACTORY_RESET_HOLD_MS     3000

static bool factory_reset_requested(void)
{
    gpio_reset_pin(FACTORY_RESET_BUTTON_GPIO);
    gpio_set_direction(FACTORY_RESET_BUTTON_GPIO, GPIO_MODE_INPUT);
    gpio_set_pull_mode(FACTORY_RESET_BUTTON_GPIO, GPIO_PULLUP_ONLY);
    vTaskDelay(pdMS_TO_TICKS(20)); /* let the pull-up settle */

    if (gpio_get_level(FACTORY_RESET_BUTTON_GPIO) != 0) {
        return false; /* BOOT button not held at power-on */
    }

    ESP_LOGW(TAG, "BOOT button held at startup - keep holding for %d ms to factory reset...",
             FACTORY_RESET_HOLD_MS);

    int waited = 0;
    while (waited < FACTORY_RESET_HOLD_MS) {
        vTaskDelay(pdMS_TO_TICKS(100));
        waited += 100;
        if (gpio_get_level(FACTORY_RESET_BUTTON_GPIO) != 0) {
            ESP_LOGI(TAG, "BOOT button released early - continuing normal boot");
            return false;
        }
    }
    ESP_LOGW(TAG, "Factory reset confirmed!");
    return true;
}

void app_main(void)
{
    /* Make sure we always transmit on the XIAO C6's onboard antenna, not
     * whatever state the (unused) external u.FL RF switch happened to be in. */
    antenna_select_internal();

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    if (factory_reset_requested()) {
        extender_config_erase();
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    extender_config_t cfg;
    extender_config_load(&cfg);

    ESP_LOGI(TAG, "Starting in %s mode", cfg.configured ? "ROUTER" : "SETUP");

    ESP_ERROR_CHECK(wifi_extender_start(&cfg));
    if (mdns_init() == ESP_OK) {
        mdns_hostname_set("cam");
        mdns_instance_name_set("Kamera P4");
        mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    }
    cam_bridge_start();
    web_server_start();
    status_led_start();

    if (!cfg.configured) {
        /* Force every DNS query from the setup network to resolve to us,
         * so joining phones get the "sign in to network" popup. */
        dns_server_config_t dns_cfg = DNS_SERVER_CONFIG_SINGLE("*", "WIFI_AP_DEF");
        start_dns_server(&dns_cfg);
        ESP_LOGI(TAG, "Setup mode: connect your phone to the WiFi network shown in the logs above "
                      "and a config page should pop up automatically (or open http://192.168.4.1).");
    }
}
