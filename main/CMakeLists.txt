set(FIRMWARE_VERSION "${PROJECT_VER}")

execute_process(
    COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY ${PROJECT_DIR}
    OUTPUT_VARIABLE GIT_COMMIT_SHORT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE git_ok
)
if(NOT git_ok EQUAL 0)
    set(GIT_COMMIT_SHORT "unknown")
endif()

execute_process(
    COMMAND git rev-parse --abbrev-ref HEAD
    WORKING_DIRECTORY ${PROJECT_DIR}
    OUTPUT_VARIABLE GIT_BRANCH
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE git_ok
)
if(NOT git_ok EQUAL 0)
    set(GIT_BRANCH "unknown")
endif()

idf_component_register(
    SRCS
        "main.c"
        "app_settings.c"
        "auth_manager.c"
        "firmware_info.c"
        "usb_cdc.c"
        "usb_descriptors.c"
        "wifi_manager.c"
        "web_server.c"
        "xdr_core.c"
        "xdr_usb.c"
    INCLUDE_DIRS "."
    REQUIRES
        driver
        esp_tinyusb
        esp_wifi
        esp_netif
        esp_http_server
        esp_psram
        esp_timer
        app_update
        tef6686
        tuner_frontend
        nvs_flash
        mbedtls
        json
        lwip
)

if(NOT CMAKE_SCRIPT_MODE_FILE)
    set(WEB_ASSET_VERSION "${FIRMWARE_VERSION}-${GIT_COMMIT_SHORT}")
    set(WEB_ASSETS_C "${CMAKE_CURRENT_BINARY_DIR}/web_assets.c")
    set(WEB_ASSETS_H "${CMAKE_CURRENT_BINARY_DIR}/web_assets.h")

    add_custom_command(
        OUTPUT "${WEB_ASSETS_C}" "${WEB_ASSETS_H}"
        COMMAND ${PYTHON} "${PROJECT_DIR}/scripts/build_web_assets.py"
            --input-dir "${CMAKE_CURRENT_SOURCE_DIR}/html"
            --output-c "${WEB_ASSETS_C}"
            --output-h "${WEB_ASSETS_H}"
            --asset-version "${WEB_ASSET_VERSION}"
        DEPENDS
            "${PROJECT_DIR}/scripts/build_web_assets.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/html/index.html"
            "${CMAKE_CURRENT_SOURCE_DIR}/html/common.css"
            "${CMAKE_CURRENT_SOURCE_DIR}/html/common.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/html/settings.html"
            "${CMAKE_CURRENT_SOURCE_DIR}/html/system.html"
        VERBATIM
    )
    target_sources(${COMPONENT_LIB} PRIVATE "${WEB_ASSETS_C}")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endif()

target_include_directories(${COMPONENT_LIB} BEFORE PRIVATE "${PROJECT_DIR}/components/tuner_frontend")

# --- Build version from git ---
string(TIMESTAMP BUILD_DATE "%Y-%m-%d")

configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/version.h.in
    ${CMAKE_CURRENT_BINARY_DIR}/version.h
    @ONLY
)

target_include_directories(${COMPONENT_LIB} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})

idf_build_get_property(build_components BUILD_COMPONENTS)
if(tinyusb IN_LIST build_components)
    set(tinyusb_name tinyusb)
else()
    set(tinyusb_name espressif__tinyusb)
endif()

idf_component_get_property(tusb_lib ${tinyusb_name} COMPONENT_LIB)
target_include_directories(${tusb_lib} BEFORE PRIVATE "${PROJECT_DIR}/components/tuner_frontend")
