cmake_minimum_required(VERSION 3.16)
project(mappoiedit CXX C ASM)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/common/config/mdk_standalone_app.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/common/config/mdk_standalone_app.cmake")
else()
    include("${CMAKE_CURRENT_SOURCE_DIR}/../common/config/mdk_standalone_app.cmake")
endif()

mdk_standalone_app(NAME mappoiedit)
