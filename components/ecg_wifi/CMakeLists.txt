idf_component_register(
    SRCS "ecg_wifi.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi esp_event esp_netif esp_http_server nvs_flash
    PRIV_REQUIRES freertos
    EMBED_FILES
        "web/index.html"
        "web/style.css"
        "web/app.js"
)