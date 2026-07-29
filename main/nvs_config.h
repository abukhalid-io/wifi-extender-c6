#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"

#define CFG_SSID_MAX_LEN 32
#define CFG_PASS_MAX_LEN 64

/* Persisted configuration for the extender, stored in NVS namespace "extender" */
typedef struct {
    bool configured;                        /* true once the user has completed setup via the phone */
    char sta_ssid[CFG_SSID_MAX_LEN + 1];     /* upstream / home WiFi to extend */
    char sta_pass[CFG_PASS_MAX_LEN + 1];
    char ap_ssid[CFG_SSID_MAX_LEN + 1];      /* new WiFi network broadcast by the extender */
    char ap_pass[CFG_PASS_MAX_LEN + 1];
} extender_config_t;

/* Loads config from NVS. If nothing is stored yet, returns a zeroed struct
 * with configured == false (ESP_OK is still returned in that case). */
esp_err_t extender_config_load(extender_config_t *cfg);

/* Saves config to NVS (creates the namespace/keys if needed). */
esp_err_t extender_config_save(const extender_config_t *cfg);

/* Erases all stored config, returning the device to first-time setup mode. */
esp_err_t extender_config_erase(void);

/* Fills `out` with a default name like "ESP32-Extender-A1B2" using the
 * last 2 bytes of the WiFi MAC address, so multiple units don't collide. */
void extender_config_default_name(char *out, size_t out_len, const char *prefix);
