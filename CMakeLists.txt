cmake_minimum_required(VERSION 3.16)

# Backend implementations are build-time exclusive. ESP-IDF otherwise
# discovers every project component even when no application target requires
# it, so explicitly remove the CCM implementation from Electra images.
if("$ENV{APP_HVAC_BACKEND}" STREQUAL "electra-cloud")
    set(EXCLUDE_COMPONENTS ccm15)
elseif(NOT "$ENV{APP_HVAC_BACKEND}" STREQUAL "ccm15")
    message(FATAL_ERROR
        "APP_HVAC_BACKEND must select exactly one of ccm15 or electra-cloud")
endif()

if("$ENV{APP_PROTOCOL_PROFILE}" STREQUAL "zigbee-matter")
    if(NOT DEFINED ENV{ESP_MATTER_PATH})
        message(FATAL_ERROR "ESP_MATTER_PATH is required for zigbee-matter")
    endif()
    set(ESP_MATTER_PATH $ENV{ESP_MATTER_PATH})
    set(MATTER_SDK_PATH ${ESP_MATTER_PATH}/connectedhomeip/connectedhomeip)
    set(ENV{ESP_MATTER_DEVICE_PATH} ${ESP_MATTER_PATH}/device_hal/device/esp32c6_devkit_c)
    include($ENV{IDF_PATH}/tools/cmake/project.cmake)
    include(${ESP_MATTER_PATH}/examples/common/cmake_common/components_include.cmake)
    include($ENV{ESP_MATTER_DEVICE_PATH}/esp_matter_device.cmake)
    set(EXTRA_COMPONENT_DIRS
        "${ESP_MATTER_PATH}/examples/common"
        "${MATTER_SDK_PATH}/config/esp32/components"
        "${ESP_MATTER_PATH}/components"
        "${ESP_MATTER_PATH}/device_hal/device"
        ${extra_components_dirs_append})
elseif("$ENV{APP_PROTOCOL_PROFILE}" STREQUAL "zigbee-hap")
    if(NOT DEFINED ENV{HOMEKIT_PATH})
        message(FATAL_ERROR "HOMEKIT_PATH is required for zigbee-hap")
    endif()
    set(EXTRA_COMPONENT_DIRS
        "$ENV{HOMEKIT_PATH}/components"
        "$ENV{HOMEKIT_PATH}/components/homekit")
    include($ENV{IDF_PATH}/tools/cmake/project.cmake)
else()
    include($ENV{IDF_PATH}/tools/cmake/project.cmake)
endif()

if(DEFINED ENV{APP_PROTOCOL_PROFILE})
    # Protocol SDKs contribute different component manifests and, in some
    # cases, intentionally select different compatible dependency versions.
    # Keep their reproducible locks isolated instead of rewriting one shared
    # lock whenever a developer switches build profiles.
    idf_build_set_property(DEPENDENCIES_LOCK
        "${CMAKE_SOURCE_DIR}/dependencies.lock.$ENV{APP_PROTOCOL_PROFILE}")
endif()

project(esp32c6_vrf_bridge)

if("$ENV{APP_PROTOCOL_PROFILE}" STREQUAL "zigbee-matter")
    idf_build_set_property(CXX_COMPILE_OPTIONS
        "-std=gnu++17;-Os;-DCHIP_HAVE_CONFIG_H;-Wno-overloaded-virtual" APPEND)
    idf_build_set_property(C_COMPILE_OPTIONS "-Os" APPEND)
endif()
