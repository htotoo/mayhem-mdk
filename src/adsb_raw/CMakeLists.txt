cmake_minimum_required(VERSION 3.16)

include(CheckCXXCompilerFlag)

project(adsb_raw CXX C ASM)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/common/standalone_application.hpp")
    set(COMMON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/common")
else()
    get_filename_component(COMMON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../common" ABSOLUTE)
endif()

set(USE_OPT "-Os -g --specs=nano.specs --specs=nosys.specs")
set(USE_COPT "-std=gnu99")

check_cxx_compiler_flag("-std=c++20" cpp20_supported)
if(cpp20_supported)
    set(USE_CPPOPT "-std=c++20")
else()
    set(USE_CPPOPT "-std=c++17")
endif()
set(USE_CPPOPT "${USE_CPPOPT} -fno-rtti -fno-exceptions -Weffc++ -Wuninitialized -fno-use-cxa-atexit")

set(USE_LINK_GC yes)
set(USE_LTO no)
set(USE_THUMB yes)
set(USE_VERBOSE_COMPILE no)
set(USE_FPU no)

# 32 KiB budget so adsb_raw.ppmp fits alongside the Cortex-M4 baseband on HackRF One.
set(LDSCRIPT "${COMMON_DIR}/config/standalone_application_baseband_linker_script.ld")

set(CSRC)
set(CPPSRC
    "${CMAKE_CURRENT_SOURCE_DIR}/standalone_application_entry.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/adsb_raw.cpp"
    "${COMMON_DIR}/standaloneviewmirror.cpp"
    "${COMMON_DIR}/ui/ui.cpp"
    "${COMMON_DIR}/ui/ui_widget.cpp"
    "${COMMON_DIR}/ui/ui_painter.cpp"
    "${COMMON_DIR}/ui/ui_focus.cpp"
    "${COMMON_DIR}/ui/ui_text.cpp"
    "${COMMON_DIR}/ui/ui_font_fixed_5x8.cpp"
    "${COMMON_DIR}/ui/ui_font_fixed_8x16.cpp"
    "${COMMON_DIR}/ui/ui_navigation.cpp"
    "${COMMON_DIR}/ui/theme.cpp"
    "${COMMON_DIR}/ui/string_format.cpp"
    "${COMMON_DIR}/ui/utility.cpp"
)
set(ACSRC)
set(ACPPSRC)
set(TCSRC)
set(TCPPSRC)
set(ASMSRC)

set(INCDIR
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${COMMON_DIR}"
    "${COMMON_DIR}/ui"
)

set(MCU cortex-m0)
set(AOPT)
set(TOPT "-mthumb -DTHUMB")
set(CWARN "-Wall -Wextra -Wstrict-prototypes")
set(CPPWARN "-Wall -Wextra -Wno-psabi")
set(DDEFS "-DLPC43XX -DLPC43XX_M0 -D__NEWLIB__ -DHACKRF_ONE -DTOOLCHAIN_GCC -DTOOLCHAIN_GCC_ARM -D_RANDOM_TCC=0")
set(DADEFS)
set(DINCDIR)
set(DLIBDIR)
set(DLIBS)
set(UDEFS)
set(UADEFS)
set(UINCDIR)
set(ULIBDIR)
set(ULIBS)

include("${COMMON_DIR}/config/rules.cmake")

add_executable(${PROJECT_NAME}.ppsi ${CSRC} ${CPPSRC} ${ASMSRC})
set_target_properties(${PROJECT_NAME}.ppsi PROPERTIES LINK_DEPENDS "${LDSCRIPT}")
separate_arguments(_m0_defs UNIX_COMMAND "${DEFS}")
target_compile_options(${PROJECT_NAME}.ppsi PRIVATE ${_m0_defs})
target_include_directories(${PROJECT_NAME}.ppsi PRIVATE . ${INCDIR})

target_link_libraries(${PROJECT_NAME}.ppsi -Wl,-Map=${PROJECT_NAME}.map)
target_link_libraries(${PROJECT_NAME}.ppsi "-Wl,--print-memory-usage")
target_link_libraries(${PROJECT_NAME}.ppsi "-Wl,-wrap,_malloc_r")
target_link_libraries(${PROJECT_NAME}.ppsi "-Wl,-wrap,_free_r")

# Cortex-M4 standalone baseband (.ppbb) built directly from common/baseband/
add_subdirectory(baseband)

add_custom_command(
    OUTPUT ${PROJECT_NAME}.ppmp
    COMMAND ${CMAKE_OBJCOPY} -v -O binary $<TARGET_FILE:${PROJECT_NAME}.ppsi> ${PROJECT_NAME}.m0.bin
    COMMAND python3 "${COMMON_DIR}/config/bundle_ppmp.py"
        ${PROJECT_NAME}.m0.bin
        "${CMAKE_CURRENT_BINARY_DIR}/baseband/adsb_raw.ppbb"
        ${PROJECT_NAME}.ppmp
    COMMAND python3 "${COMMON_DIR}/config/create_header.py" ${PROJECT_NAME}.ppmp ${PROJECT_NAME}.h
    DEPENDS ${PROJECT_NAME}.ppsi adsb_raw_bb "${CMAKE_CURRENT_BINARY_DIR}/baseband/adsb_raw.ppbb"
)

add_custom_target(
    ${PROJECT_NAME} ALL
    DEPENDS ${PROJECT_NAME}.ppmp
)
