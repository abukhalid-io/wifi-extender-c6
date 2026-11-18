idf_component_register(
    SRCS
        "main.c"
        "antenna.c"
        "nvs_config.c"
        "status_led.c"
        "wifi_extender.c"
        "web_server.c"
        "cam_bridge.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES
        esp_wifi
        esp_event
        esp_netif
        esp_timer
        nvs_flash
        esp_http_server
        json
        driver
        dns_server
        mdns
    EMBED_FILES "index.html" "web_app.html"
)
