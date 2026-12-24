cmake_minimum_required(VERSION 3.20)
set(SDK ${CMAKE_CURRENT_LIST_DIR}/../OXI-ONE-MK1-SDK CACHE PATH "OXI ONE MK1 SDK")
set(CMAKE_TOOLCHAIN_FILE ${SDK}/cmake/arm-none-eabi.cmake)
project(oxi_fugue C CXX ASM)
set(CMAKE_C_STANDARD 11)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
add_subdirectory(${SDK} oxi_one_sdk)
set(RELEASE "" CACHE STRING "Version to show at power-on, set by release.sh")
add_custom_target(version BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/version.c
    COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_CURRENT_LIST_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/version.c -DRELEASE=${RELEASE}
            -P ${CMAKE_CURRENT_LIST_DIR}/version.cmake VERBATIM)
oxi_one_add_firmware(oxi_fugue src/main.c src/ui.c src/fugue.c src/cvout.c src/saves.c src/midiout.c
    ${CMAKE_CURRENT_BINARY_DIR}/version.c USB_NAME "OXI Fugue")
add_dependencies(oxi_fugue version)
target_include_directories(oxi_fugue PRIVATE ${SDK}/examples/common)
target_compile_options(oxi_fugue PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra>)
