#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "nvs_config.h"

/* Live status, updated by WiFi/IP events, read by the web server for the
 * dashboard page (GET /status). */
typedef struct {
    bool sta_enabled;   /* true if cfg says we should be connecting to a home WiFi at all */
    bool sta_connected;
    char sta_ip[16];
    int8_t sta_rssi;
    int ap_client_count;
} extender_status_t;

/* Brings up AP+STA WiFi according to `cfg`:
 *  - AP is always started (setup-mode SSID if !cfg->configured, otherwise cfg->ap_ssid/ap_pass).
 *  - STA connects only if cfg->configured && cfg->sta_ssid is non-empty, and auto-retries on
 *    disconnect.
 *  - Once STA gets an IP: NAPT is enabled on the AP netif, STA is set as the default netif,
 *    and the AP's DHCP server hands out the upstream router's DNS server - this is what makes
 *    devices connected to the extender's AP get real internet access (this is the actual
 *    "extender"/NAT-router behavior).
 */
esp_err_t wifi_extender_start(const extender_config_t *cfg);

/* Returns a snapshot of the current connection status. */
void wifi_extender_get_status(extender_status_t *out);
