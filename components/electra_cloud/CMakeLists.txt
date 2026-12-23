idf_component_register(
    SRCS "electra_cloud.cpp" "http_transport.cpp" "benchmark.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_event esp_http_client esp_netif esp_timer esp_wifi json mbedtls nvs_flash)
