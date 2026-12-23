set(app_sources
        "main.cpp"
        "electra_e2e.cpp"
        "build_profile.cpp"
        "production_ui.cpp"
        "wallpaper_asset.cpp"
        "simulated_zones.cpp"
        "system_telemetry.cpp"
        "wifi_manager.cpp"
        "zigbee_probe.cpp"
        "zigbee_ui.cpp")

set(app_private_requirements
        app_bsp
        pmicpower
        lvgl__lvgl
        esp_wifi
        esp_event
        esp_netif
        esp_system
        app_update
        nvs_flash
        esp-zigbee-lib
        esp_coex)
list(APPEND app_private_requirements zone_core ui_core hvac_backend)
if("$ENV{APP_HVAC_BACKEND}" STREQUAL "electra-cloud")
    list(APPEND app_private_requirements electra_cloud)
endif()
set(app_private_include_dirs ".")

if("$ENV{APP_PROTOCOL_PROFILE}" STREQUAL "zigbee-matter")
    list(APPEND app_sources "matter_probe.cpp" "matter_ui.cpp")
elseif("$ENV{APP_PROTOCOL_PROFILE}" STREQUAL "zigbee-hap")
    list(APPEND app_sources "hap_probe.cpp")
    list(APPEND app_private_requirements esp_hap_core esp_hap_apple_profiles)
endif()

if("$ENV{APP_PROTOCOL_PROFILE}" STREQUAL "zigbee-matter")
    # Matter headers expose CHIP and NimBLE types. Use public requirements here
    # so those implementation include paths reach the application component.
    idf_component_register(
        SRCS ${app_sources}
        INCLUDE_DIRS "."
        PRIV_INCLUDE_DIRS ${app_private_include_dirs}
        REQUIRES ${app_private_requirements} esp_matter esp_matter_bridge bt chip
        EMBED_FILES "assets/wallpaper-sunset.rgb565")
else()
    idf_component_register(
        SRCS ${app_sources}
        INCLUDE_DIRS "."
        PRIV_INCLUDE_DIRS ${app_private_include_dirs}
        PRIV_REQUIRES ${app_private_requirements}
        EMBED_FILES "assets/wallpaper-sunset.rgb565")
endif()

if("$ENV{APP_PROTOCOL_PROFILE}" STREQUAL "zigbee-matter")
    # CHIP generates build-configuration headers into its component build
    # directory. Make the relationship explicit so clean parallel builds do
    # not compile this component before those headers exist.
    add_dependencies(${COMPONENT_LIB} chip_gn)
    target_include_directories(${COMPONENT_LIB} PRIVATE
        "${CMAKE_BINARY_DIR}/esp-idf/chip/src/include"
        "${CMAKE_BINARY_DIR}/esp-idf/chip/include"
        "${CMAKE_BINARY_DIR}/esp-idf/chip/gen/include")
    target_compile_options(${COMPONENT_LIB} PRIVATE "-DCHIP_HAVE_CONFIG_H")
endif()
