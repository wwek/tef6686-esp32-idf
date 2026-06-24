if(NOT DEFINED INPUT OR NOT DEFINED OUTPUT OR NOT DEFINED ASSET_VERSION)
    message(FATAL_ERROR "INPUT, OUTPUT and ASSET_VERSION are required")
endif()

file(READ "${INPUT}" content)
string(REPLACE "__ASSET_VERSION__" "${ASSET_VERSION}" content "${content}")
file(WRITE "${OUTPUT}" "${content}")
