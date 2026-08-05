cmake_minimum_required(VERSION 3.16)
project(avrcore VERSION 0.1.0 LANGUAGES C)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "Build somewhere else, e.g. cmake -B build")
endif()

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(AVRCORE_BUILD_TESTS "Build the tests" ON)

# -Wsign-conversion is spelled out even though -Wconversion implies it: at -O2
# the optimiser proves enough ranges to hide violations that come back at -O0.
if(NOT MSVC)
    set(AVRCORE_WARNINGS
        -Wall -Wextra -Wpedantic -Werror
        -Wconversion -Wsign-conversion -Wshadow)
endif()

add_library(avrcore STATIC
    src/core/avr.c
    src/core/memory.c
    src/core/flags.c
    src/core/decode.c
    src/core/exec.c
    src/core/irq.c
    src/core/peripherals.c
    src/core/gpio.c
    src/core/timer.c
    src/core/usart.c
    src/core/eeprom.c)

target_include_directories(avrcore
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    PRIVATE src/core)
target_compile_options(avrcore PRIVATE ${AVRCORE_WARNINGS})

add_executable(avrcore-run src/tools/main.c src/tools/ihex.c src/tools/disasm.c)
target_link_libraries(avrcore-run PRIVATE avrcore)
target_include_directories(avrcore-run PRIVATE src/tools)
target_compile_options(avrcore-run PRIVATE ${AVRCORE_WARNINGS})

if(AVRCORE_BUILD_TESTS)
    enable_testing()
    foreach(suite decode flags memory exec irq peripherals integration)
        add_executable(test_${suite} tests/test_${suite}.c)
        target_link_libraries(test_${suite} PRIVATE avrcore)
        target_include_directories(test_${suite} PRIVATE tests)
        target_compile_options(test_${suite} PRIVATE ${AVRCORE_WARNINGS})
        add_test(NAME ${suite} COMMAND test_${suite})
    endforeach()
endif()

install(TARGETS avrcore ARCHIVE DESTINATION lib)
install(DIRECTORY include/avrcore DESTINATION include)
