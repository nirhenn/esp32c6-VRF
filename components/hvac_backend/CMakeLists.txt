set(selected_backend_source "")

if("$ENV{APP_HVAC_BACKEND}" STREQUAL "ccm15")
    set(selected_backend_source "ccm15_backend.cpp")
elseif("$ENV{APP_HVAC_BACKEND}" STREQUAL "electra-cloud")
    set(selected_backend_source "electra_cloud_backend.cpp")
else()
    message(FATAL_ERROR
        "APP_HVAC_BACKEND must select exactly one of ccm15 or electra-cloud")
endif()

idf_component_register(
    SRCS "backend_contract.cpp" ${selected_backend_source}
    INCLUDE_DIRS "include")
