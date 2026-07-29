#pragma once

#include "esp_err.h"
#include "esp_http_server.h"

/* Starts the HTTP server that serves the phone-facing web UI:
 *   GET  /        -> single-page app (setup wizard + status dashboard)
 *   GET  /status  -> JSON status (used by the page's JS)
 *   GET  /scan    -> JSON list of nearby WiFi networks
 *   POST /save    -> save new config to NVS and reboot
 *   POST /reset   -> erase config and reboot back into setup mode
 * Any other path returns a redirect to "/", which is what makes phones pop up
 * the "Sign in to network" captive portal prompt during first-time setup.
 */
httpd_handle_t web_server_start(void);
