cmake_minimum_required(VERSION 3.16)

project(Adza_pcb_studio VERSION 0.8.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ADZA_BUILD_APP   "Compilar la aplicación de escritorio (requiere Qt 6)" ON)
option(ADZA_BUILD_TESTS "Compilar las pruebas automatizadas"                   ON)

# ---------------------------------------------------------------------------
# Dependencias incluidas en el repositorio
# ---------------------------------------------------------------------------
add_subdirectory(external/clipper2)

add_library(miniz STATIC external/miniz/miniz.c external/miniz/miniz.h)
target_include_directories(miniz PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/external/miniz)

# ---------------------------------------------------------------------------
# Núcleo: C++17 puro, sin dependencia de Qt (geometría, parsers, máquina)
# ---------------------------------------------------------------------------
add_subdirectory(src/core)

# ---------------------------------------------------------------------------
# Aplicación Qt
# ---------------------------------------------------------------------------
if(ADZA_BUILD_APP)
    find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Concurrent)
    # Opcional: conexión serie con la CNC (Qt Maintenance Tool → Additional Libraries → Qt Serial Port)
    find_package(Qt6 QUIET COMPONENTS SerialPort)
    if(TARGET Qt6::SerialPort)
        message(STATUS "Qt Serial Port encontrado: conexión con la CNC activada")
    else()
        message(WARNING "No se encontró Qt Serial Port: la aplicación no podrá conectarse a la CNC real "
                        "(instálelo con el Qt Maintenance Tool: Additional Libraries → Qt Serial Port)")
    endif()
    qt_standard_project_setup()
    add_subdirectory(src/app)
endif()

# ---------------------------------------------------------------------------
# Pruebas (doctest + CTest)
# ---------------------------------------------------------------------------
if(ADZA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
