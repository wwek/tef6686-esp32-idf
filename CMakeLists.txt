cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED BOARD OR "${BOARD}" STREQUAL "")
    set(BOARD "headless_esp32s3")
endif()

set(BOARD_DIR "${CMAKE_CURRENT_LIST_DIR}/boards/${BOARD}")
if(NOT EXISTS "${BOARD_DIR}/board.cmake")
    message(FATAL_ERROR "Unknown BOARD='${BOARD}'. Expected ${BOARD_DIR}/board.cmake")
endif()

include("${BOARD_DIR}/board.cmake")

if(NOT DEFINED SDKCONFIG_DEFAULTS OR "${SDKCONFIG_DEFAULTS}" STREQUAL "")
    set(SDKCONFIG_DEFAULTS "${BOARD_DIR}/sdkconfig.defaults")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp32-tef6686-tuner VERSION 0.1.4)
