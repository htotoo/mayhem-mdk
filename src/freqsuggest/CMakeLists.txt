cmake_minimum_required(VERSION 3.16)
get_filename_component(APP_NAME "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
project(${APP_NAME} CXX C ASM)

# Automatically rebuild embedded freq_db.hpp whenever freqsuggest.csv is updated.
set(_CSV_FILE "${CMAKE_CURRENT_SOURCE_DIR}/freqsuggest.csv")
set(_DB_HDR   "${CMAKE_CURRENT_SOURCE_DIR}/freq_db.hpp")
set(_GEN_PY   "${CMAKE_CURRENT_SOURCE_DIR}/gen_db.py")
if(EXISTS "${_CSV_FILE}" AND EXISTS "${_GEN_PY}")
    if(NOT EXISTS "${_DB_HDR}" OR "${_CSV_FILE}" IS_NEWER_THAN "${_DB_HDR}")
        execute_process(
            COMMAND python3 "${_GEN_PY}" "${_CSV_FILE}" "${_DB_HDR}"
            RESULT_VARIABLE _gen_rc
        )
        if(NOT _gen_rc EQUAL 0)
            message(FATAL_ERROR "gen_db.py failed with code ${_gen_rc}")
        endif()
    endif()
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/common/config/mdk_standalone_app.cmake")
    set(_MDK_COMMON "${CMAKE_CURRENT_SOURCE_DIR}/common")
else()
    set(_MDK_COMMON "${CMAKE_CURRENT_SOURCE_DIR}/../common")
endif()
include("${_MDK_COMMON}/config/mdk_standalone_app.cmake")

# Enforce 64 KiB M0 RAM budget so freqsuggest runs on every HackRF One (legacy & v5+) and HackRF Pro.
mdk_standalone_app(
    LDSCRIPT "${_MDK_COMMON}/config/standalone_application_linker_script.ld"
)
