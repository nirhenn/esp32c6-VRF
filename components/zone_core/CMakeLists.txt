idf_component_register(
    SRCS "zone_types.cpp" "zone_registry.cpp" "hvac_command_queue.cpp"
         "zone_persistence.cpp" "zone_nvs_store.cpp"
    INCLUDE_DIRS "include"
    REQUIRES nvs_flash)
