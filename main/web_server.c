#include <string.h>
#include <stdlib.h>

#include "web_server.h"
#include "cam_bridge.h"
#include "wifi_extender.h"
#include "nvs_config.h"

#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_system.h"
#include "cJSON.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "web_server";

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[]   asm("_binary_index_html_end");

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(1200));
    esp_restart();
}

static void schedule_restart(void)
{
    xTaskCreate(restart_task, "restart_task", 2048, NULL, 5, NULL);
}

/* ---------- GET / ---------- */

static esp_err_t setup_get_handler(httpd_req_t *req);

static esp_err_t root_get_handler(httpd_req_t *req)
{
    extender_config_t c;
    extender_config_load(&c);
    if (c.configured) return cam_bridge_page(req);
    return setup_get_handler(req);
}

static esp_err_t setup_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, index_html_start, index_html_end - index_html_start);
    return ESP_OK;
}

/* ---------- GET /status ---------- */
static esp_err_t status_get_handler(httpd_req_t *req)
{
    extender_config_t cfg;
    extender_config_load(&cfg);

    extender_status_t st;
    wifi_extender_get_status(&st);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "configured", cfg.configured);
    cJSON_AddStringToObject(root, "sta_ssid", cfg.sta_ssid);
    cJSON_AddBoolToObject(root, "sta_connected", st.sta_connected);
    cJSON_AddStringToObject(root, "sta_ip", st.sta_ip);
    cJSON_AddNumberToObject(root, "sta_rssi", st.sta_rssi);
    cJSON_AddStringToObject(root, "ap_ssid", cfg.ap_ssid);
    cJSON_AddNumberToObject(root, "ap_clients", st.ap_client_count);

    char default_name[CFG_SSID_MAX_LEN + 1];
    extender_config_default_name(default_name, sizeof(default_name), "ESP32-Extender");
    cJSON_AddStringToObject(root, "default_ap_name", default_name);

    char *json = cJSON_PrintUnformatted(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);
    free(json);
    cJSON_Delete(root);
    return ESP_OK;
}

/* ---------- GET /scan ---------- */
static esp_err_t scan_get_handler(httpd_req_t *req)
{
    wifi_scan_config_t scan_cfg = { .show_hidden = false };
    esp_err_t err = esp_wifi_scan_start(&scan_cfg, true); /* blocking */
    cJSON *arr = cJSON_CreateArray();

    if (err == ESP_OK) {
        uint16_t num = 0;
        esp_wifi_scan_get_ap_num(&num);
        if (num > 25) {
            num = 25;
        }
        if (num > 0) {
            wifi_ap_record_t *records = calloc(num, sizeof(wifi_ap_record_t));
            if (records) {
                esp_wifi_scan_get_ap_records(&num, records);
                for (int i = 0; i < num; i++) {
                    if (records[i].ssid[0] == 0) {
                        continue; /* hidden SSID */
                    }
                    cJSON *item = cJSON_CreateObject();
                    cJSON_AddStringToObject(item, "ssid", (const char *)records[i].ssid);
                    cJSON_AddNumberToObject(item, "rssi", records[i].rssi);
                    cJSON_AddBoolToObject(item, "secure", records[i].authmode != WIFI_AUTH_OPEN);
                    cJSON_AddItemToArray(arr, item);
                }
                free(records);
            }
        }
    } else {
        ESP_LOGW(TAG, "WiFi scan failed: %s", esp_err_to_name(err));
    }

    char *json = cJSON_PrintUnformatted(arr);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);
    free(json);
    cJSON_Delete(arr);
    return ESP_OK;
}

static esp_err_t read_request_body(httpd_req_t *req, char *buf, size_t buf_len)
{
    int total = req->content_len;
    if (total <= 0 || total >= (int)buf_len) {
        return ESP_FAIL;
    }
    int received = 0;
    while (received < total) {
        int r = httpd_req_recv(req, buf + received, total - received);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            return ESP_FAIL;
        }
        received += r;
    }
    buf[total] = '\0';
    return ESP_OK;
}

static void send_json_error(httpd_req_t *req, const char *status, const char *message)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", false);
    cJSON_AddStringToObject(root, "message", message);
    char *json = cJSON_PrintUnformatted(root);
    httpd_resp_sendstr(req, json);
    free(json);
    cJSON_Delete(root);
}

/* ---------- POST /save ---------- */
static esp_err_t save_post_handler(httpd_req_t *req)
{
    char buf[512];
    if (read_request_body(req, buf, sizeof(buf)) != ESP_OK) {
        send_json_error(req, "400 Bad Request", "Data yang dikirim terlalu besar atau kosong");
        return ESP_FAIL;
    }

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        send_json_error(req, "400 Bad Request", "Format data tidak valid");
        return ESP_FAIL;
    }

    /* Start from the currently stored config so blank password fields can
     * mean "keep the previous value" (we never send stored passwords back
     * to the browser, so this is the only sane way to support "edit"). */
    extender_config_t cfg;
    extender_config_load(&cfg);

    const cJSON *j_sta_ssid = cJSON_GetObjectItem(root, "sta_ssid");
    const cJSON *j_sta_pass = cJSON_GetObjectItem(root, "sta_pass");
    const cJSON *j_ap_ssid  = cJSON_GetObjectItem(root, "ap_ssid");
    const cJSON *j_ap_pass  = cJSON_GetObjectItem(root, "ap_pass");

    if (!cJSON_IsString(j_sta_ssid) || strlen(j_sta_ssid->valuestring) == 0) {
        cJSON_Delete(root);
        send_json_error(req, "400 Bad Request", "Nama WiFi rumah wajib diisi");
        return ESP_FAIL;
    }
    strlcpy(cfg.sta_ssid, j_sta_ssid->valuestring, sizeof(cfg.sta_ssid));

    if (cJSON_IsString(j_sta_pass) && strlen(j_sta_pass->valuestring) > 0) {
        strlcpy(cfg.sta_pass, j_sta_pass->valuestring, sizeof(cfg.sta_pass));
    } /* else: keep whatever was already in cfg.sta_pass */

    if (cJSON_IsString(j_ap_ssid) && strlen(j_ap_ssid->valuestring) > 0) {
        strlcpy(cfg.ap_ssid, j_ap_ssid->valuestring, sizeof(cfg.ap_ssid));
    } else if (strlen(cfg.ap_ssid) == 0) {
        extender_config_default_name(cfg.ap_ssid, sizeof(cfg.ap_ssid), "ESP32-Extender");
    }

    if (cJSON_IsString(j_ap_pass) && strlen(j_ap_pass->valuestring) > 0) {
        strlcpy(cfg.ap_pass, j_ap_pass->valuestring, sizeof(cfg.ap_pass));
    } /* else: keep whatever was already in cfg.ap_pass (may be empty = open) */

    cJSON_Delete(root);

    if (strlen(cfg.ap_pass) > 0 && strlen(cfg.ap_pass) < 8) {
        send_json_error(req, "400 Bad Request", "Password WiFi extender minimal 8 karakter (atau kosongkan)");
        return ESP_FAIL;
    }
    if (strlen(cfg.sta_pass) > 0 && strlen(cfg.sta_pass) < 8) {
        send_json_error(req, "400 Bad Request", "Password WiFi rumah minimal 8 karakter (atau kosongkan jika open)");
        return ESP_FAIL;
    }

    cfg.configured = true;

    if (extender_config_save(&cfg) != ESP_OK) {
        send_json_error(req, "500 Internal Server Error", "Gagal menyimpan pengaturan ke memori perangkat");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true,\"message\":\"Tersimpan, perangkat akan restart\"}");

    ESP_LOGI(TAG, "Config saved via web UI, restarting to apply...");
    schedule_restart();
    return ESP_OK;
}

/* ---------- POST /reset ---------- */
static esp_err_t reset_post_handler(httpd_req_t *req)
{
    extender_config_erase();
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true,\"message\":\"Direset, perangkat akan restart\"}");
    ESP_LOGI(TAG, "Config erased via web UI, restarting into setup mode...");
    schedule_restart();
    return ESP_OK;
}

/* Any unknown path -> redirect to "/". This is what makes phones show the
 * "Sign in to network" captive portal popup during first-time setup. */
static esp_err_t http_404_handler(httpd_req_t *req, httpd_err_code_t err)
{
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    httpd_resp_send(req, "Redirect to the extender setup page", HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

httpd_handle_t web_server_start(void)
{
    esp_log_level_set("httpd_uri", ESP_LOG_ERROR);
    esp_log_level_set("httpd_txrx", ESP_LOG_ERROR);
    esp_log_level_set("httpd_parse", ESP_LOG_ERROR);

    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_open_sockets = 12; /* beberapa penonton MJPEG sekaligus; LWIP_MAX_SOCKETS dinaikkan juga (sdkconfig.defaults) */
    config.lru_purge_enable = true;
    config.max_uri_handlers = 16;
    config.stack_size = 8192;

    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start HTTP server");
        return NULL;
    }

    static const httpd_uri_t root_uri     = { .uri = "/",       .method = HTTP_GET,  .handler = root_get_handler };
    static const httpd_uri_t status_uri   = { .uri = "/status", .method = HTTP_GET,  .handler = status_get_handler };
    static const httpd_uri_t scan_uri     = { .uri = "/scan",   .method = HTTP_GET,  .handler = scan_get_handler };
    static const httpd_uri_t save_uri     = { .uri = "/save",   .method = HTTP_POST, .handler = save_post_handler };
    static const httpd_uri_t reset_uri    = { .uri = "/reset",  .method = HTTP_POST, .handler = reset_post_handler };

    static const httpd_uri_t setup_uri    = { .uri = "/setup",  .method = HTTP_GET,  .handler = setup_get_handler };
    httpd_register_uri_handler(server, &root_uri);
    httpd_register_uri_handler(server, &setup_uri);
    httpd_register_uri_handler(server, &status_uri);
    httpd_register_uri_handler(server, &scan_uri);
    httpd_register_uri_handler(server, &save_uri);
    httpd_register_uri_handler(server, &reset_uri);
    cam_bridge_register(server);
    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, http_404_handler);

    ESP_LOGI(TAG, "Web UI ready on port %d", config.server_port);
    return server;
}
