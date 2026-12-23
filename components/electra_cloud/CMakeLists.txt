idf_component_register(
    SRCS "electra_cloud.cpp" "http_transport.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_client esp_netif esp_timer json mbedtls nvs_flash)
