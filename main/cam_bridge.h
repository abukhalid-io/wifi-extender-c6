#pragma once
#include "esp_http_server.h"

/* Receives JPEG frames from the ESP32-P4 over UART1 (D6=GPIO16 TX, D7=GPIO17 RX)
 * and serves them to WiFi clients:
 *   GET /cam           viewer page
 *   GET /stream        MJPEG stream
 *   GET /snapshot.jpg  single frame
 *   GET /camstatus     JSON
 * Wire format: "JPG!" | len u32 LE | jpeg | "END!" */
void cam_bridge_start(void);
void cam_bridge_register(httpd_handle_t server);
esp_err_t cam_bridge_page(httpd_req_t *req);
