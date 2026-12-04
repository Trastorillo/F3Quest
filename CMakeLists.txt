cmake_minimum_required(VERSION 3.22)
project(f3quest C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Lectores de los datos del usuario: sin dependencias, compilan en PC y en Android.
add_library(f3data STATIC
    src/data/inflate.cpp
    src/data/bsa.cpp
    src/data/esm.cpp
    src/data/nif.cpp
    src/data/dds.cpp
    src/world/cell.cpp
    src/world/collision.cpp
    src/world/actor.cpp
    src/world/exterior.cpp)
target_include_directories(f3data PUBLIC src)
# Hilo de carga de los exteriores
find_package(Threads REQUIRED)
target_link_libraries(f3data PUBLIC Threads::Threads)
if(MSVC)
    target_compile_options(f3data PRIVATE /W4 /utf-8)
    target_compile_definitions(f3data PUBLIC _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(f3data PRIVATE -Wall -Wextra)
endif()

if(ANDROID)
    add_subdirectory(android)
else()
    add_executable(f3info tools/f3info.cpp tools/preview.cpp)
    target_link_libraries(f3info PRIVATE f3data)
    if(MSVC)
        target_compile_options(f3info PRIVATE /utf-8)
    endif()
endif()

# Órdenes de f3info para los exteriores
if(NOT ANDROID)
    target_sources(f3info PRIVATE tools/f3info_exterior.cpp)
endif()
