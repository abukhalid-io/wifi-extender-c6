/*
 * WiFi extender core: AP+STA (APSTA) mode with NAPT-based NAT routing.
 *
 * Adapted from Espressif's official ESP-IDF example:
 * https://github.com/espressif/esp-idf/tree/master/examples/wifi/softap_sta
 * (SPDX-License-Identifier: Unlicense OR CC0-1.0)
 *
 * Extended with: NVS-driven config (instead of compile-time Kconfig), a
 * dedicated "setup AP" for first-time phone-based configuration, and
 * automatic STA reconnect with backoff so the extender keeps trying to
 * rejoin the home router if it goes down/comes back.
 */

#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_mac.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "lwip/inet.h"

#if IP_NAPT
#include "lwip/lwip_napt.h"
#endif

#include "wifi_extender.h"

#define DHCPS_OFFER_DNS 0x02
#define STA_RECONNECT_DELAY_MS 3000

static const char *TAG_AP = "wifi_ap";
static const char *TAG_STA = "wifi_sta";

static esp_netif_t *s_netif_ap = NULL;
static esp_netif_t *s_netif_sta = NULL;
static esp_timer_handle_t s_reconnect_timer = NULL;

static bool s_sta_enabled = false; /* true if cfg says we should attempt/keep a STA connection */
static extender_status_t s_status = {0};

static void sync_ap_dns_from_sta(void)
{
    esp_netif_dns_info_t dns;
    if (esp_netif_get_dns_info(s_netif_sta, ESP_NETIF_DNS_MAIN, &dns) != ESP_OK) {
        return;
    }
    uint8_t dhcps_offer_option = DHCPS_OFFER_DNS;
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_netif_dhcps_stop(s_netif_ap));
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_netif_dhcps_option(s_netif_ap, ESP_NETIF_OP_SET,
                                                          ESP_NETIF_DOMAIN_NAME_SERVER,
                                                          &dhcps_offer_option, sizeof(dhcps_offer_option)));
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_netif_set_dns_info(s_netif_ap, ESP_NETIF_DNS_MAIN, &dns));
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_netif_dhcps_start(s_netif_ap));
}

static void reconnect_timer_cb(void *arg)
{
    if (s_sta_enabled) {
        ESP_LOGI(TAG_STA, "Retrying connection to home WiFi...");
        esp_wifi_connect();
    }
}

static void schedule_reconnect(void)
{
    if (!s_reconnect_timer) {
        return;
    }
    esp_timer_stop(s_reconnect_timer); /* no-op if not running */
    esp_timer_start_once(s_reconnect_timer, STA_RECONNECT_DELAY_MS * 1000ULL);
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STACONNECTED) {
        wifi_event_ap_staconnected_t *e = (wifi_event_ap_staconnected_t *) event_data;
        s_status.ap_client_count++;
        ESP_LOGI(TAG_AP, "Phone/device joined the extender network, AID=%d", e->aid);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STADISCONNECTED) {
        wifi_event_ap_stadisconnected_t *e = (wifi_event_ap_stadisconnected_t *) event_data;
        if (s_status.ap_client_count > 0) {
            s_status.ap_client_count--;
        }
        ESP_LOGI(TAG_AP, "Device left the extender network, AID=%d", e->aid);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        if (s_sta_enabled) {
            esp_wifi_connect();
        }
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *e = (wifi_event_sta_disconnected_t *) event_data;
        s_status.sta_connected = false;
        s_status.sta_ip[0] = '\0';
        ESP_LOGW(TAG_STA, "Disconnected from home WiFi (reason=%d)", e->reason);
        if (s_sta_enabled) {
            schedule_reconnect();
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *) event_data;
        snprintf(s_status.sta_ip, sizeof(s_status.sta_ip), IPSTR, IP2STR(&e->ip_info.ip));
        s_status.sta_connected = true;
        ESP_LOGI(TAG_STA, "Connected to home WiFi, got IP: %s", s_status.sta_ip);

        /* Make the STA link the default route, share its DNS with the AP's DHCP clients,
         * and enable NAPT so devices on the extender's AP get real internet access. */
        esp_netif_set_default_netif(s_netif_sta);
        sync_ap_dns_from_sta();
        if (esp_netif_napt_enable(s_netif_ap) != ESP_OK) {
            ESP_LOGE(TAG_STA, "Failed to enable NAPT on the extender AP netif");
        }
    }
}

static esp_netif_t *start_ap(const char *ssid, const char *pass)
{
    esp_netif_t *netif = esp_netif_create_default_wifi_ap();

    wifi_config_t ap_cfg = {
        .ap = {
            .channel = 1,
            .max_connection = 8,
            .pmf_cfg = { .required = false },
        },
    };
    strlcpy((char *)ap_cfg.ap.ssid, ssid, sizeof(ap_cfg.ap.ssid));
    ap_cfg.ap.ssid_len = strlen(ssid);
    strlcpy((char *)ap_cfg.ap.password, pass, sizeof(ap_cfg.ap.password));
    ap_cfg.ap.authmode = (strlen(pass) == 0) ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    /* Pin the cipher explicitly. The ESP32-C6 is 802.11ax-capable and can
     * negotiate GCMP-128 instead of CCMP depending on boot-to-boot RF/mode
     * state, even though the same authmode/password is used every time.
     * Windows (and other clients) cache the negotiated cipher in the saved
     * profile on first connect; if a later boot offers a different cipher,
     * the client's cached profile no longer matches ("cipher not found")
     * and it silently drops the connection and roams to another known
     * network instead. Forcing CCMP keeps this identical across reboots. */
    if (strlen(pass) != 0) {
        ap_cfg.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
    }

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    ESP_LOGI(TAG_AP, "Extender network up. SSID:'%s' password:'%s'", ssid, pass);
    return netif;
}

static esp_netif_t *start_sta(const char *ssid, const char *pass)
{
    esp_netif_t *netif = esp_netif_create_default_wifi_sta();

    wifi_config_t sta_cfg = {
        .sta = {
            .scan_method = WIFI_ALL_CHANNEL_SCAN,
            .failure_retry_cnt = 0, /* we handle retries ourselves, forever */
            .threshold.authmode = WIFI_AUTH_WPA_PSK,
            .sae_pwe_h2e = WPA3_SAE_PWE_BOTH,
        },
    };
    strlcpy((char *)sta_cfg.sta.ssid, ssid, sizeof(sta_cfg.sta.ssid));
    strlcpy((char *)sta_cfg.sta.password, pass, sizeof(sta_cfg.sta.password));
    if (strlen(pass) == 0) {
        sta_cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
    }

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
    ESP_LOGI(TAG_STA, "Will connect to home WiFi SSID:'%s'", ssid);
    return netif;
}

esp_err_t wifi_extender_start(const extender_config_t *cfg)
{
    memset(&s_status, 0, sizeof(s_status));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    const esp_timer_create_args_t timer_args = {
        .callback = &reconnect_timer_cb,
        .name = "sta_reconnect",
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &s_reconnect_timer));

    wifi_init_config_t wifi_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));

    char ap_ssid[CFG_SSID_MAX_LEN + 1];
    char ap_pass[CFG_PASS_MAX_LEN + 1];

    if (cfg->configured && strlen(cfg->ap_ssid) > 0) {
        strlcpy(ap_ssid, cfg->ap_ssid, sizeof(ap_ssid));
        strlcpy(ap_pass, cfg->ap_pass, sizeof(ap_pass));
    } else {
        /* First boot / not configured yet: open setup network, unique per device */
        extender_config_default_name(ap_ssid, sizeof(ap_ssid), "ESP32-Extender-Setup");
        ap_pass[0] = '\0';
    }
    s_netif_ap = start_ap(ap_ssid, ap_pass);

    s_sta_enabled = cfg->configured && strlen(cfg->sta_ssid) > 0;
    s_status.sta_enabled = s_sta_enabled;
    if (s_sta_enabled) {
        s_netif_sta = start_sta(cfg->sta_ssid, cfg->sta_pass);
    } else {
        s_netif_sta = esp_netif_create_default_wifi_sta();
        ESP_LOGI(TAG_STA, "No home WiFi configured yet - waiting for setup via phone");
    }

    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE); /* hemat daya WiFi menyebabkan jeda pada stream video */
    return ESP_OK;
}

void wifi_extender_get_status(extender_status_t *out)
{
    *out = s_status;
    wifi_ap_record_t info;
    if (esp_wifi_sta_get_ap_info(&info) == ESP_OK) {
        out->sta_rssi = info.rssi;
    }
}
