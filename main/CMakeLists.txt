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

set(MAIN_SRCS
    "main.c"
    "app_settings.c"
    "auth_manager.c"
    "board_rtc.c"
    "eibi_sync.c"
    "firmware_info.c"
    "logbook_service.c"
    "presets_store.c"
    "storage_fs.c"
    "wifi_manager.c"
    "web_server.c"
    "web_audio_kick_policy.c"
    "web_audio_stream.c"
    "xdr_proto_util.c"
    "xdr_sys.c"
    "xdr_core.c"
    "xdr_ble.c"
    "xdr_tcp.c"
)

if(CONFIG_TEF_RTC_AUTODETECT)
    list(APPEND MAIN_SRCS "board_rtc_codec.c")
endif()

set(MAIN_INCLUDE_DIRS ".")

set(MAIN_REQUIRES
    driver
    esp_wifi
    esp_netif
    esp_http_client
    esp_http_server
    esp_timer
    app_update
    tef6686
    tuner_frontend
    nvs_flash
    mbedtls
    json
    lwip
    joltwallet__littlefs
    espressif__mdns
)

if((IDF_TARGET STREQUAL "esp32s2" OR IDF_TARGET STREQUAL "esp32s3" OR IDF_TARGET STREQUAL "esp32p4") AND NOT CONFIG_TEF_BOARD_ATTAKY)
    list(APPEND MAIN_SRCS
        "usb_cdc.c"
        "usb_descriptors.c"
        "xdr_usb.c"
    )
    list(APPEND MAIN_REQUIRES
        esp_tinyusb
        esp_psram
        bt
    )
elseif(CONFIG_TEF_BOARD_ATTAKY)
    list(APPEND MAIN_REQUIRES
        esp_psram
    )
endif()

if(IDF_TARGET STREQUAL "esp32" OR IDF_TARGET STREQUAL "esp32s3")
    list(APPEND MAIN_REQUIRES
        esp_lcd
        esp_adc
    )
endif()

if(CONFIG_TEF_UI_ENABLED)
    list(APPEND MAIN_SRCS
        "ui/ui_storage.c"
        "ui/ui_gfx.c"
        "ui/ui_audiocues.c"
        "ui/ui_games.c"
        "ui/ui_touch.c"
        "ui/ui_input_logic.c"
        "ui/ui_input.c"
        "ui/ui_presenter.c"
        "ui/ui_layout_320x240.c"
        "ui/ui_app.c"
    )
    if(CONFIG_TEF_UI_PANEL_ST7789)
        list(APPEND MAIN_SRCS "ui/ui_display_st7789.c")
    else()
        list(APPEND MAIN_SRCS "ui/ui_display_ili9341.c")
    endif()
    list(APPEND MAIN_INCLUDE_DIRS "ui")
    if(CONFIG_TEF_BOARD_DP666)
        list(APPEND MAIN_SRCS "../boards/dp666/board_input_dp666.c")
        list(APPEND MAIN_INCLUDE_DIRS "../boards/dp666")
    elseif(CONFIG_TEF_BOARD_ATTAKY)
        list(APPEND MAIN_SRCS "../boards/attaky/board_input_attaky.c")
        list(APPEND MAIN_INCLUDE_DIRS "../boards/attaky")
    elseif(CONFIG_TEF_BOARD_DISPLAY_ESP32S3)
        list(APPEND MAIN_SRCS "../boards/display_esp32s3/board_input_display_s3.c")
        list(APPEND MAIN_INCLUDE_DIRS "../boards/display_esp32s3")
    endif()
    list(APPEND MAIN_REQUIRES
        esp_lcd
        esp_adc
    )
endif()

idf_component_register(
    SRCS ${MAIN_SRCS}
    INCLUDE_DIRS ${MAIN_INCLUDE_DIRS}
    REQUIRES ${MAIN_REQUIRES}
)

if(NOT CMAKE_SCRIPT_MODE_FILE)
    set(WEB_ASSET_VERSION "${FIRMWARE_VERSION}-${GIT_COMMIT_SHORT}")
    set(WEB_ASSET_BUILD_DIR "${CMAKE_CURRENT_BINARY_DIR}/web_assets")

    find_program(GZIP_TOOL gzip)
    if(NOT GZIP_TOOL)
        message(FATAL_ERROR "gzip was not found; required for Web asset pre-compression")
    endif()

    file(MAKE_DIRECTORY "${WEB_ASSET_BUILD_DIR}")

    function(add_gzipped_web_asset source_file output_name needs_version)
        set(prepared_file "${WEB_ASSET_BUILD_DIR}/${output_name}")
        set(gzip_file "${prepared_file}.gz")

        if(needs_version)
            add_custom_command(
                OUTPUT "${prepared_file}"
                COMMAND ${CMAKE_COMMAND}
                    "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/html/${source_file}"
                    "-DOUTPUT=${prepared_file}"
                    "-DASSET_VERSION=${WEB_ASSET_VERSION}"
                    -P "${PROJECT_DIR}/scripts/prepare_web_asset.cmake"
                DEPENDS
                    "${CMAKE_CURRENT_SOURCE_DIR}/html/${source_file}"
                    "${PROJECT_DIR}/scripts/prepare_web_asset.cmake"
                VERBATIM
            )
        else()
            add_custom_command(
                OUTPUT "${prepared_file}"
                COMMAND ${CMAKE_COMMAND} -E copy
                    "${CMAKE_CURRENT_SOURCE_DIR}/html/${source_file}"
                    "${prepared_file}"
                DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/html/${source_file}"
                VERBATIM
            )
        endif()

        add_custom_command(
            OUTPUT "${gzip_file}"
            COMMAND "${GZIP_TOOL}" -9 -n -c "${prepared_file}" > "${gzip_file}"
            DEPENDS "${prepared_file}"
            VERBATIM
        )
        target_add_binary_data(${COMPONENT_LIB} "${gzip_file}" BINARY)
    endfunction()

    add_gzipped_web_asset("index.html" "index.html" TRUE)
    add_gzipped_web_asset("common.css" "common.css" FALSE)
    add_gzipped_web_asset("common.js" "common.js" FALSE)
    add_gzipped_web_asset("settings.html" "settings.html" TRUE)
    add_gzipped_web_asset("system.html" "system.html" TRUE)

    add_custom_target(web_asset_report ALL
        COMMAND ${CMAKE_COMMAND} -E echo "Web assets are versioned as ${WEB_ASSET_VERSION} and pre-compressed with gzip"
    )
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
elseif(espressif__tinyusb IN_LIST build_components)
    set(tinyusb_name espressif__tinyusb)
endif()

if(DEFINED tinyusb_name)
    idf_component_get_property(tusb_lib ${tinyusb_name} COMPONENT_LIB)
    target_include_directories(${tusb_lib} BEFORE PRIVATE "${PROJECT_DIR}/components/tuner_frontend")
endif()
