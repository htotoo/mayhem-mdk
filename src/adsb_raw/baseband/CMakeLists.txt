# Cortex-M4 standalone ADS-B baseband (.ppbb) — self-contained from common/baseband/.
set(CMAKE_C_FLAGS "")
set(CMAKE_CXX_FLAGS "")
set(CMAKE_ASM_FLAGS "")
set(CMAKE_EXE_LINKER_FLAGS "")

include("${COMMON_DIR}/baseband/standalone_baseband.cmake")

add_standalone_baseband(adsb_raw_bb
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/adsb_raw.ppbb"
    SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/adsb_raw_bb.cpp"
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/.."
    FLASH_SIZE 40k
    RAM_SIZE 32k
)
