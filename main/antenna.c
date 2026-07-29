#include "antenna.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#define XIAO_C6_RF_SWITCH_POWER_GPIO   GPIO_NUM_3
#define XIAO_C6_RF_SWITCH_SELECT_GPIO  GPIO_NUM_14

static const char *TAG = "antenna";

void antenna_select_internal(void)
{
    gpio_reset_pin(XIAO_C6_RF_SWITCH_POWER_GPIO);
    gpio_set_direction(XIAO_C6_RF_SWITCH_POWER_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(XIAO_C6_RF_SWITCH_POWER_GPIO, 0); /* activate RF switch control */

    vTaskDelay(pdMS_TO_TICKS(50));

    gpio_reset_pin(XIAO_C6_RF_SWITCH_SELECT_GPIO);
    gpio_set_direction(XIAO_C6_RF_SWITCH_SELECT_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(XIAO_C6_RF_SWITCH_SELECT_GPIO, 0); /* LOW = built-in ceramic antenna */

    ESP_LOGI(TAG, "Antenna: onboard ceramic antenna selected (GPIO3=LOW, GPIO14=LOW)");
}
