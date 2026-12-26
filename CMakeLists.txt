cmake_minimum_required(VERSION 3.20)
project(CooldownManager VERSION 3.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(cmv3_core STATIC
    src/location_sort.cpp
    src/overlay_config.cpp
    src/persistence_loot.cpp
    src/scarlett_fitness.cpp
)
target_include_directories(cmv3_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
if(MSVC)
    target_compile_options(cmv3_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(cmv3_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(WIN32)
    add_library(cooldown_manager_v3 MODULE
        src/win_memory.cpp
        src/plugin.cpp
    )
    target_include_directories(cooldown_manager_v3 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vise
    )
    target_link_libraries(cooldown_manager_v3 PRIVATE cmv3_core psapi)
    set_target_properties(cooldown_manager_v3 PROPERTIES
        PREFIX ""
        SUFFIX ".asi"
    )
    if(MSVC)
        target_compile_options(cooldown_manager_v3 PRIVATE /W4 /permissive-)
        target_compile_definitions(cooldown_manager_v3 PRIVATE NOMINMAX)
    endif()
endif()

enable_testing()
add_executable(cmv3_tests tests/cmv3_tests.cpp)
target_link_libraries(cmv3_tests PRIVATE cmv3_core)
add_test(NAME cmv3_tests COMMAND cmv3_tests)
