#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cam_bridge.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"

#define CAM_UART      UART_NUM_1
#define CAM_TX_GPIO   16   /* XIAO D6 -> P4 GPIO21 (RX) */
#define CAM_RX_GPIO   17   /* XIAO D7 <- P4 GPIO20 (TX) */
#define CAM_BAUD      4000000
#define MAX_JPEG      (60 * 1024)
#define MAX_LAN_JSON  (16 * 1024)
#define BOUNDARY      "frame"

static const char *TAG = "cam";
static uint8_t *s_rx;       /* frame being assembled */
static uint8_t *s_last;     /* newest complete frame */
static size_t s_last_len;
static uint32_t s_seq, s_bad;
static int64_t s_last_us;
static SemaphoreHandle_t s_mtx;
static char s_net[400];
static int64_t s_net_us;
static uint8_t *s_lan_rx;   /* staging: frame LAN! yang sedang diterima */
static char *s_lan;         /* publikasi: JSON LAN lengkap terakhir (JSON mentah dari P4, diteruskan apa adanya) */
static size_t s_lan_len;
static int64_t s_lan_us;

static int read_exact(uint8_t *dst, size_t n, int timeout_ms)
{
    size_t got = 0;
    while (got < n) {
        int r = uart_read_bytes(CAM_UART, dst + got, n - got, pdMS_TO_TICKS(timeout_ms));
        if (r <= 0) return -1;
        got += r;
    }
    return 0;
}

static void rx_task(void *arg)
{
    for (;;) {
        /* resync on magic: "JPG!" / "NET!" / "LAN!" */
        uint8_t m[4] = {0};
        for (;;) {
            uint8_t b;
            if (uart_read_bytes(CAM_UART, &b, 1, pdMS_TO_TICKS(1000)) != 1) continue;
            m[0] = m[1]; m[1] = m[2]; m[2] = m[3]; m[3] = b;
            if (!memcmp(m, "JPG!", 4) || !memcmp(m, "NET!", 4) || !memcmp(m, "LAN!", 4)) break;
        }
        const bool is_net = !memcmp(m, "NET!", 4);
        const bool is_lan = !memcmp(m, "LAN!", 4);
        uint8_t lb[4];
        if (read_exact(lb, 4, 500) < 0) continue;
        uint32_t len = lb[0] | (lb[1] << 8) | (lb[2] << 16) | ((uint32_t)lb[3] << 24);

        if (is_net) { /* JSON info Ethernet dari P4 */
            uint8_t nb[sizeof(s_net)];
            if (len < 2 || len >= sizeof(nb)) { s_bad++; continue; }
            uint8_t ntr[4];
            if (read_exact(nb, len, 500) < 0 || read_exact(ntr, 4, 500) < 0 || memcmp(ntr, "END!", 4)) { s_bad++; continue; }
            xSemaphoreTake(s_mtx, portMAX_DELAY);
            memcpy(s_net, nb, len);
            s_net[len] = 0;
            s_net_us = esp_timer_get_time();
            xSemaphoreGive(s_mtx);
            continue;
        }
        if (is_lan) { /* JSON daftar perangkat LAN dari P4 */
            if (len < 2 || len >= MAX_LAN_JSON) { s_bad++; continue; }
            uint8_t ltr[4];
            if (read_exact(s_lan_rx, len, 800) < 0 || read_exact(ltr, 4, 500) < 0 || memcmp(ltr, "END!", 4)) { s_bad++; continue; }
            xSemaphoreTake(s_mtx, portMAX_DELAY);
            memcpy(s_lan, s_lan_rx, len);
            s_lan_len = len;
            s_lan_us = esp_timer_get_time();
            xSemaphoreGive(s_mtx);
            continue;
        }

        if (len < 4 || len > MAX_JPEG) { s_bad++; continue; }
        if (read_exact(s_rx, len, 500) < 0) { s_bad++; continue; }
        uint8_t tr[4];
        if (read_exact(tr, 4, 500) < 0 || memcmp(tr, "END!", 4) || s_rx[0] != 0xFF || s_rx[1] != 0xD8) { s_bad++; continue; }
        xSemaphoreTake(s_mtx, portMAX_DELAY);
        memcpy(s_last, s_rx, len);
        s_last_len = len;
        s_seq++;
        s_last_us = esp_timer_get_time();
        xSemaphoreGive(s_mtx);
    }
}

/* Buffer penonton tumbuh sesuai ukuran frame sebenarnya (bukan MAX_JPEG tetap),
 * karena heap C6 tanpa PSRAM terlalu sempit untuk beberapa buffer 60 KB. */
static uint32_t wait_frame_dyn(uint32_t last, uint8_t **buf, size_t *cap, size_t *len, int timeout_ms)
{
    for (int w = 0; w <= timeout_ms; w += 10) {
        xSemaphoreTake(s_mtx, portMAX_DELAY);
        if (s_seq != last && s_last_len) {
            if (s_last_len <= *cap) {
                memcpy(*buf, s_last, s_last_len);
                *len = s_last_len;
                uint32_t s = s_seq;
                xSemaphoreGive(s_mtx);
                return s;
            }
            size_t need = s_last_len + 2048;
            xSemaphoreGive(s_mtx);
            uint8_t *nb = realloc(*buf, need);
            if (!nb) return 0;
            *buf = nb; *cap = need;
            continue;
        }
        xSemaphoreGive(s_mtx);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return 0;
}

static uint32_t wait_frame(uint32_t last, uint8_t *dst, size_t *len, int timeout_ms)
{
    for (int w = 0; w <= timeout_ms; w += 10) {
        xSemaphoreTake(s_mtx, portMAX_DELAY);
        if (s_seq != last && s_last_len) {
            memcpy(dst, s_last, s_last_len);
            *len = s_last_len;
            uint32_t s = s_seq;
            xSemaphoreGive(s_mtx);
            return s;
        }
        xSemaphoreGive(s_mtx);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return 0;
}

static esp_err_t stream_get(httpd_req_t *req)
{
    uint8_t *buf = malloc(MAX_JPEG);
    if (!buf) return ESP_ERR_NO_MEM;
    httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=" BOUNDARY);
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    uint32_t seq = 0;
    esp_err_t err = ESP_OK;
    while (err == ESP_OK) {
        size_t len = 0;
        uint32_t s = wait_frame(seq, buf, &len, 5000);
        if (!s) continue;
        seq = s;
        char hdr[96];
        int n = snprintf(hdr, sizeof(hdr), "--" BOUNDARY "\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n", (unsigned)len);
        err = httpd_resp_send_chunk(req, hdr, n);
        if (err == ESP_OK) err = httpd_resp_send_chunk(req, (const char *)buf, len);
        if (err == ESP_OK) err = httpd_resp_send_chunk(req, "\r\n", 2);
    }
    free(buf);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

/* Penonton banyak: handler async menyerahkan request ke worker task supaya
 * httpd task (satu per instance) tidak terblokir. Jumlah worker = batas penonton. */
#define STREAM_WORKERS 2
static QueueHandle_t s_viewq;
static volatile int s_viewers; /* hanya diubah httpd task (++) dan worker (--) */

static void stream_worker(void *arg)
{
    for (;;) {
        httpd_req_t *req;
        xQueueReceive(s_viewq, &req, portMAX_DELAY);
        uint8_t *buf = malloc(12 * 1024);
        size_t cap = buf ? 12 * 1024 : 0;
        if (buf) {
            httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=" BOUNDARY);
            httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
            uint32_t seq = 0;
            esp_err_t err = ESP_OK;
            while (err == ESP_OK) {
                size_t len = 0;
                uint32_t s = wait_frame_dyn(seq, &buf, &cap, &len, 5000);
                if (!s) continue;
                seq = s;
                char hdr[96];
                int n = snprintf(hdr, sizeof(hdr), "--" BOUNDARY "\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n", (unsigned)len);
                err = httpd_resp_send_chunk(req, hdr, n);
                if (err == ESP_OK) err = httpd_resp_send_chunk(req, (const char *)buf, len);
                if (err == ESP_OK) err = httpd_resp_send_chunk(req, "\r\n", 2);
            }
            free(buf);
        } else {
            httpd_resp_set_status(req, "503 Service Unavailable");
            httpd_resp_sendstr(req, "memori habis");
        }
        httpd_req_async_handler_complete(req);
        __atomic_fetch_sub(&s_viewers, 1, __ATOMIC_SEQ_CST);
    }
}

static esp_err_t stream_get_async(httpd_req_t *req)
{
    httpd_req_t *areq = NULL;
    if (s_viewers >= STREAM_WORKERS) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_sendstr(req, "penonton penuh");
        return ESP_OK;
    }
    if (httpd_req_async_handler_begin(req, &areq) != ESP_OK) return ESP_FAIL;
    __atomic_fetch_add(&s_viewers, 1, __ATOMIC_SEQ_CST);
    if (xQueueSend(s_viewq, &areq, 0) != pdTRUE) {
        __atomic_fetch_sub(&s_viewers, 1, __ATOMIC_SEQ_CST);
        httpd_resp_set_status(areq, "503 Service Unavailable");
        httpd_resp_sendstr(areq, "penonton penuh");
        httpd_req_async_handler_complete(areq);
    }
    return ESP_OK;
}

static esp_err_t snap_get(httpd_req_t *req)
{
    size_t cap = 12 * 1024, len = 0;
    uint8_t *buf = malloc(cap);
    if (!buf || !wait_frame_dyn(0, &buf, &cap, &len, 3000)) {
        free(buf);
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_sendstr(req, "belum ada frame dari P4");
        return ESP_OK;
    }
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_send(req, (const char *)buf, len);
    free(buf);
    return ESP_OK;
}

static esp_err_t status_get(httpd_req_t *req)
{
    char j[128];
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    int age = s_seq ? (int)((esp_timer_get_time() - s_last_us) / 1000) : -1;
    snprintf(j, sizeof(j), "{\"frames\":%u,\"bad\":%u,\"last_ms_ago\":%d,\"last_bytes\":%u}",
             (unsigned)s_seq, (unsigned)s_bad, age, (unsigned)s_last_len);
    xSemaphoreGive(s_mtx);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, j);
    return ESP_OK;
}

static esp_err_t net_get(httpd_req_t *req)
{
    char j[sizeof(s_net) + 48];
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (s_net[0]) {
        int age = (int)((esp_timer_get_time() - s_net_us) / 1000);
        /* sisipkan age_ms di depan: ganti '{' pembuka */
        snprintf(j, sizeof(j), "{\"age_ms\":%d,%s", age, s_net + 1);
    } else {
        snprintf(j, sizeof(j), "{\"age_ms\":-1}");
    }
    xSemaphoreGive(s_mtx);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, j);
    return ESP_OK;
}

/* Daftar perangkat LAN hasil scan P4 -- JSON diteruskan apa adanya dari P4,
 * cuma disisipi age_ms (umur data) seperti /net. */
static esp_err_t lanscan_get(httpd_req_t *req)
{
    char *buf = malloc(MAX_LAN_JSON + 64);
    if (!buf) return ESP_ERR_NO_MEM;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    int n;
    if (s_lan_len > 0) {
        int age = (int)((esp_timer_get_time() - s_lan_us) / 1000);
        n = snprintf(buf, MAX_LAN_JSON + 64, "{\"age_ms\":%d,", age);
        size_t body = s_lan_len > 0 ? s_lan_len - 1 : 0; /* skip '{' pembuka P4 */
        if (body < MAX_LAN_JSON) {
            memcpy(buf + n, s_lan + 1, body);
            n += body;
        }
    } else {
        n = snprintf(buf, MAX_LAN_JSON + 64,
                      "{\"age_ms\":-1,\"subnet\":\"-\",\"count\":0,\"scanning\":false,\"hosts\":[]}");
    }
    xSemaphoreGive(s_mtx);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, buf, n);
    free(buf);
    return ESP_OK;
}

extern const char web_app_html_start[] asm("_binary_web_app_html_start");
extern const char web_app_html_end[]   asm("_binary_web_app_html_end");

esp_err_t cam_bridge_page(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, web_app_html_start, web_app_html_end - web_app_html_start);
    return ESP_OK;
}

static esp_err_t manifest_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/manifest+json");
    return httpd_resp_sendstr(req,
        "{\"name\":\"Kamera P4\",\"short_name\":\"Kamera\",\"start_url\":\"/\",\"scope\":\"/\","
        "\"display\":\"standalone\",\"orientation\":\"portrait\",\"background_color\":\"#0b0d12\","
        "\"theme_color\":\"#0b0d12\",\"icons\":[{\"src\":\"/icon.svg\",\"sizes\":\"any\","
        "\"type\":\"image/svg+xml\",\"purpose\":\"any maskable\"}]}");
}

static esp_err_t icon_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "image/svg+xml");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
    return httpd_resp_sendstr(req,
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 512 512'><rect width='512' height='512' fill='#0b0d12'/>"
        "<rect x='96' y='168' width='320' height='200' rx='36' fill='#2f8fff'/><circle cx='256' cy='268' r='62' fill='#0b0d12'/>"
        "<circle cx='256' cy='268' r='34' fill='#eef1f6'/><rect x='196' y='128' width='120' height='50' rx='14' fill='#2f8fff'/></svg>");
}

/* esp_http_server memproses semua request di SATU task per instance: selama
 * handler /stream masih terbuka (dia loop selamanya mengirim frame), seluruh
 * endpoint LAIN di instance yang sama ikut macet. Makanya /stream dan
 * /snapshot.jpg (yang juga bisa menunggu lama) dipisah ke httpd instance
 * KEDUA (port 8081), supaya /camstatus /net /lanscan /cam tetap responsif
 * walau ada orang sedang nonton video. */
#define STREAM_PORT 8081
static httpd_handle_t s_stream_srv;

void cam_bridge_register(httpd_handle_t server)
{
    /* /stream dan /snapshot.jpg TETAP didaftarkan juga di sini (port 80) demi
     * kompatibilitas dengan APK (CamFragment memanggil port 80 langsung, dan
     * APK tidak boleh diubah) dan link lama. Web app baru (web_app.html)
     * memakai instance kedua di bawah (port 8081) supaya videonya tidak
     * memblokir /camstatus /net /lanscan miliknya sendiri. */
    static const httpd_uri_t u[] = {
        { .uri = "/cam", .method = HTTP_GET, .handler = cam_bridge_page },
        { .uri = "/stream", .method = HTTP_GET, .handler = stream_get },
        { .uri = "/snapshot.jpg", .method = HTTP_GET, .handler = snap_get },
        { .uri = "/camstatus", .method = HTTP_GET, .handler = status_get },
        { .uri = "/net", .method = HTTP_GET, .handler = net_get },
        { .uri = "/lanscan", .method = HTTP_GET, .handler = lanscan_get },
        { .uri = "/manifest.webmanifest", .method = HTTP_GET, .handler = manifest_get },
        { .uri = "/icon.svg", .method = HTTP_GET, .handler = icon_get },
    };
    for (int i = 0; i < 8; i++) httpd_register_uri_handler(server, &u[i]);

    httpd_config_t scfg = HTTPD_DEFAULT_CONFIG();
    scfg.server_port = STREAM_PORT;
    scfg.ctrl_port += 1; /* instance kedua butuh ctrl_port sendiri */
    scfg.max_open_sockets = 8; /* beberapa penonton video sekaligus */
    scfg.lru_purge_enable = true;
    scfg.stack_size = 6144;
    if (httpd_start(&s_stream_srv, &scfg) == ESP_OK) {
        static const httpd_uri_t su[] = {
            { .uri = "/stream", .method = HTTP_GET, .handler = stream_get_async },
            { .uri = "/snapshot.jpg", .method = HTTP_GET, .handler = snap_get },
        };
        s_viewq = xQueueCreate(STREAM_WORKERS, sizeof(httpd_req_t *));
        for (int i = 0; i < STREAM_WORKERS; i++)
            xTaskCreate(stream_worker, "vw", 4096, NULL, 4, NULL);
        for (int i = 0; i < 2; i++) httpd_register_uri_handler(s_stream_srv, &su[i]);
        ESP_LOGI(TAG, "Video server di port %d (/stream /snapshot.jpg)", STREAM_PORT);
    } else {
        ESP_LOGE(TAG, "Gagal start video server di port %d", STREAM_PORT);
    }
}

void cam_bridge_start(void)
{
    s_mtx = xSemaphoreCreateMutex();
    s_rx = malloc(MAX_JPEG);
    s_last = malloc(MAX_JPEG);
    s_lan_rx = malloc(MAX_LAN_JSON);
    s_lan = malloc(MAX_LAN_JSON);
    configASSERT(s_mtx && s_rx && s_last && s_lan_rx && s_lan);
    s_lan[0] = 0;
    uart_config_t c = {
        .baud_rate = CAM_BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(CAM_UART, 16 * 1024, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(CAM_UART, &c));
    ESP_ERROR_CHECK(uart_set_pin(CAM_UART, CAM_TX_GPIO, CAM_RX_GPIO, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    xTaskCreate(rx_task, "cam_rx", 4096, NULL, 6, NULL);
    ESP_LOGI(TAG, "UART1 TX=%d RX=%d @%d", CAM_TX_GPIO, CAM_RX_GPIO, CAM_BAUD);
}
