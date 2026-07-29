#include <string.h>
#include <stdio.h>

#include "nvs_config.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_mac.h"

static const char *TAG = "nvs_config";
static const char *NS = "extender";

esp_err_t extender_config_load(extender_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));

    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        /* Never configured yet - not an error, caller sees configured == false */
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t configured_u8 = 0;
    nvs_get_u8(h, "configured", &configured_u8);
    cfg->configured = configured_u8 != 0;

    size_t len;

    len = sizeof(cfg->sta_ssid);
    nvs_get_str(h, "sta_ssid", cfg->sta_ssid, &len);

    len = sizeof(cfg->sta_pass);
    nvs_get_str(h, "sta_pass", cfg->sta_pass, &len);

    len = sizeof(cfg->ap_ssid);
    nvs_get_str(h, "ap_ssid", cfg->ap_ssid, &len);

    len = sizeof(cfg->ap_pass);
    nvs_get_str(h, "ap_pass", cfg->ap_pass, &len);

    nvs_close(h);
    return ESP_OK;
}

esp_err_t extender_config_save(const extender_config_t *cfg)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open (rw) failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_u8(h, "configured", cfg->configured ? 1 : 0);
    if (err == ESP_OK) err = nvs_set_str(h, "sta_ssid", cfg->sta_ssid);
    if (err == ESP_OK) err = nvs_set_str(h, "sta_pass", cfg->sta_pass);
    if (err == ESP_OK) err = nvs_set_str(h, "ap_ssid", cfg->ap_ssid);
    if (err == ESP_OK) err = nvs_set_str(h, "ap_pass", cfg->ap_pass);
    if (err == ESP_OK) err = nvs_commit(h);

    nvs_close(h);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to save config: %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t extender_config_erase(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_erase_all(h);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

void extender_config_default_name(char *out, size_t out_len, const char *prefix)
{
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(out, out_len, "%s-%02X%02X", prefix, mac[4], mac[5]);
}
