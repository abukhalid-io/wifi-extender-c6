#include "status_led.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "wifi_extender.h"

#define USER_LED_GPIO GPIO_NUM_15 /* XIAO ESP32-C6 onboard USER LED, active-low */

#define HEARTBEAT_ON_MS   100
#define HEARTBEAT_OFF_MS  900
#define ERROR_BLINK_MS    150

static void led_set(bool on)
{
    gpio_set_level(USER_LED_GPIO, on ? 0 : 1); /* active-low */
}

static void status_led_task(void *arg)
{
    while (1) {
        extender_status_t st;
        wifi_extender_get_status(&st);
        bool error = st.sta_enabled && !st.sta_connected;

        if (error) {
            led_set(true);
            vTaskDelay(pdMS_TO_TICKS(ERROR_BLINK_MS));
            led_set(false);
            vTaskDelay(pdMS_TO_TICKS(ERROR_BLINK_MS));
        } else {
            led_set(true);
            vTaskDelay(pdMS_TO_TICKS(HEARTBEAT_ON_MS));
            led_set(false);
            vTaskDelay(pdMS_TO_TICKS(HEARTBEAT_OFF_MS));
        }
    }
}

void status_led_start(void)
{
    gpio_reset_pin(USER_LED_GPIO);
    gpio_set_direction(USER_LED_GPIO, GPIO_MODE_OUTPUT);
    led_set(false);

    xTaskCreate(status_led_task, "status_led", 2048, NULL, tskIDLE_PRIORITY + 1, NULL);
}
