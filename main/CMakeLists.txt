idf_component_register(
    SRCS
        "main.c"
        "antenna.c"
        "nvs_config.c"
        "status_led.c"
        "wifi_extender.c"
        "web_server.c"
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
    EMBED_FILES "index.html"
)
