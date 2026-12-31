# Compila con Celta el C de un proyecto. Se incluye antes de project():
#
#   include(<prefijo>/share/celta/cmake/Celta.cmake)
#   project(app LANGUAGES C)
#   find_package(CELTA REQUIRED)
#   target_link_libraries(app PRIVATE CELTA::std)
#
# CELTA_LLVM_ROOT elige otro SDK de LLVM.
include_guard(GLOBAL)

file(REAL_PATH "${CMAKE_CURRENT_LIST_DIR}/../../.." celta_prefix)
set(celta "${celta_prefix}/bin/celta")
if(CMAKE_C_COMPILER AND NOT CMAKE_C_COMPILER STREQUAL celta AND NOT CMAKE_C_COMPILER STREQUAL "${celta};cc")
    message(FATAL_ERROR "Este árbol ya usa ${CMAKE_C_COMPILER}. Incluye Celta antes de project() "
        "y configura con cmake --fresh")
endif()
set(CMAKE_C_COMPILER "${celta};cc" CACHE STRING "Celta" FORCE)
file(GLOB package "${celta_prefix}/lib*/cmake/CELTA" "${celta_prefix}/lib/*/cmake/CELTA")
set(CELTA_DIR "${package}" CACHE PATH "Paquete de Celta" FORCE)

set(CELTA_DRIVER "\"${celta}\" cc")
if(NOT CELTA_LLVM_ROOT)
    set(CELTA_LLVM_ROOT "$ENV{CELTA_LLVM_ROOT}")
endif()
if(CELTA_LLVM_ROOT)
    # Lo necesitan la configuración y también cada orden de la compilación.
    set(ENV{CELTA_LLVM_ROOT} "${CELTA_LLVM_ROOT}")
    foreach(phase IN ITEMS COMPILER LINKER)
        list(PREPEND CMAKE_C_${phase}_LAUNCHER env "CELTA_LLVM_ROOT=${CELTA_LLVM_ROOT}")
    endforeach()
    set(CELTA_DRIVER "env \"CELTA_LLVM_ROOT=${CELTA_LLVM_ROOT}\" ${CELTA_DRIVER}")
    set(sdk "${CELTA_LLVM_ROOT}")
else()
    set(sdk "${celta_prefix}/share/celta/llvm")
    if(NOT EXISTS "${sdk}")
        message(FATAL_ERROR "${celta_prefix} no incluye el SDK de LLVM. Instala con ./install.sh "
            "o indica CELTA_LLVM_ROOT")
    endif()
endif()
# CMake propone el compilador de C para Objective-C, y pierde el argumento cc.
foreach(language IN ITEMS OBJC OBJCXX)
    if(NOT CMAKE_${language}_COMPILER AND NOT DEFINED ENV{${language}})
        find_program(CMAKE_${language}_COMPILER NAMES clang HINTS "${sdk}/bin")
    endif()
endforeach()
# CMake los busca junto a celta para la optimización entre módulos.
set(CMAKE_C_COMPILER_AR "${sdk}/bin/llvm-ar" CACHE FILEPATH "Archivador de LLVM" FORCE)
set(CMAKE_C_COMPILER_RANLIB "${sdk}/bin/llvm-ranlib" CACHE FILEPATH "Índice de archivos de LLVM" FORCE)

# El editor lee estas órdenes fuera del entorno de la compilación.
if(CMAKE_HOST_APPLE AND NOT CMAKE_OSX_SYSROOT)
    execute_process(COMMAND xcrun --show-sdk-path OUTPUT_VARIABLE sysroot
        OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    set(CMAKE_OSX_SYSROOT "${sysroot}" CACHE PATH "SDK de macOS" FORCE)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(database "${CMAKE_SOURCE_DIR}/compile_commands.json")
if(NOT EXISTS "${database}")
    # Puede quedar el enlace a un árbol que ya no existe.
    file(REMOVE "${database}")
    file(RELATIVE_PATH original "${CMAKE_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/compile_commands.json")
    file(CREATE_LINK "${original}" "${database}" RESULT ignored SYMBOLIC)
endif()
