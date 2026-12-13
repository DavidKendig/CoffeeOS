cmake_minimum_required(VERSION 3.20)
project(coffeeos-desktop CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION" COFFEEOS_VERSION LIMIT_COUNT 1)
add_compile_definitions(COFFEEOS_VERSION="${COFFEEOS_VERSION}")

find_package(PkgConfig REQUIRED)
pkg_check_modules(GUI REQUIRED IMPORTED_TARGET x11 xrandr cairo pangocairo fontconfig gdk-pixbuf-2.0 vterm)
pkg_check_modules(BASE REQUIRED IMPORTED_TARGET libcrypto alsa)
find_package(Threads REQUIRED)

# Everything that needs no display: files, audio, settings.
file(GLOB CORE_SOURCES CONFIGURE_DEPENDS src/core/*.cpp src/media/*.cpp src/sys/*.cpp)
add_library(core STATIC ${CORE_SOURCES})
target_include_directories(core PUBLIC src)
target_link_libraries(core PUBLIC PkgConfig::BASE Threads::Threads)

# One program: the desktop itself, and every application in it.
file(GLOB GUI_SOURCES CONFIGURE_DEPENDS src/kit/*.cpp src/apps/*.cpp src/shell/*.cpp src/main.cpp)
add_executable(coffeeos ${GUI_SOURCES})
target_link_libraries(coffeeos PRIVATE core PkgConfig::GUI)
install(TARGETS coffeeos RUNTIME DESTINATION bin)

option(COFFEEOS_TESTS "Build the checks" ON)
if(COFFEEOS_TESTS)
    enable_testing()
    file(GLOB TESTS CONFIGURE_DEPENDS tests/*_test.cpp)
    foreach(source ${TESTS})
        get_filename_component(name ${source} NAME_WE)
        add_executable(${name} ${source})
        target_include_directories(${name} PRIVATE tests)
        target_link_libraries(${name} PRIVATE core)
        add_test(NAME ${name} COMMAND ${name})
    endforeach()
endif()
