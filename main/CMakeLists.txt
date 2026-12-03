idf_component_register(
    SRCS "main.cpp" "wifi_manager.cpp" "wifi_ui.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES
        app_bsp
        pmicpower
        lvgl__lvgl
        esp_wifi
        esp_event
        esp_netif
        app_update
        nvs_flash
        spiffs)
