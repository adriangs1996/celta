cmake_minimum_required(VERSION 3.21)
project(CELTA VERSION 0.1.4 LANGUAGES C)

include(GNUInstallDirs)
if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
    include(CTest)
    set(celta_testing_default "${BUILD_TESTING}")
else()
    set(celta_testing_default OFF)
endif()

option(CELTA_BUILD_TESTING "Compilar e instalar los allocators de pruebas y std para ASan y TSan" "${celta_testing_default}")
option(CELTA_BUILD_EXAMPLES "Compilar los ejemplos" "${PROJECT_IS_TOP_LEVEL}")
option(CELTA_SANITIZERS "Activar AddressSanitizer y UndefinedBehaviorSanitizer" OFF)
option(CELTA_THREAD_SANITIZER "Activar ThreadSanitizer por separado" OFF)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

include(cmake/CELTAClang.cmake)
celta_check_compiler(C)
message(STATUS "Celta: LLVM Clang ${CELTA_CLANG_VERSION} en ${celta_llvm_root}")
# Un prefijo compartido puede contener archivos ajenos.
set(celta_obsolete
    "${CMAKE_INSTALL_LIBDIR}/cmake/CDELTA"
    "${CMAKE_INSTALL_INCLUDEDIR}/cdelta")
if(NOT CELTA_BUILD_TESTING)
    list(APPEND celta_obsolete "${CMAKE_INSTALL_INCLUDEDIR}/std/testing.h"
         "${CMAKE_INSTALL_LIBDIR}/libcelta_testing.a")
endif()
foreach(path IN LISTS celta_obsolete)
    if(NOT IS_ABSOLUTE "${path}")
        set(path "\${CMAKE_INSTALL_PREFIX}/${path}")
    endif()
    install(CODE "
        if(EXISTS \"\$ENV{DESTDIR}${path}\")
            message(FATAL_ERROR \"Celta: prefijo incompatible. Usa otro prefijo para conservar ${path}\")
        endif()")
endforeach()
# std está escrita en Celta: la compila el celta recibido como compilador o el de este proyecto.
if(celta_native_driver)
    set(celta_frontend_default OFF)
else()
    set(celta_frontend_default ON)
endif()
option(CELTA_BUILD_FRONTEND "Compilar el frontend celta y las herramientas de editor" ${celta_frontend_default})
if(NOT CELTA_BUILD_FRONTEND AND NOT celta_native_driver)
    message(FATAL_ERROR "Celta necesita celta. Activa CELTA_BUILD_FRONTEND o usa celta cc como compilador de C")
endif()
if(CELTA_BUILD_FRONTEND)
    enable_language(CXX)
    celta_check_compiler(CXX)
    celta_check_sdk(LLVM)
    find_package(LLVM ${CELTA_CLANG_VERSION} EXACT REQUIRED CONFIG)
    add_subdirectory(compiler)
    add_subdirectory(editors)
endif()

if(CELTA_THREAD_SANITIZER AND CELTA_SANITIZERS)
    message(FATAL_ERROR "TSan y ASan requieren perfiles separados")
elseif(CELTA_THREAD_SANITIZER)
    set(celta_sanitize -fsanitize=thread)
elseif(CELTA_SANITIZERS)
    set(celta_sanitize -fsanitize=address,undefined)
endif()
if(celta_sanitize)
    add_compile_options(${celta_sanitize} -fno-omit-frame-pointer)
endif()

add_subdirectory(src/std)
if(CELTA_BUILD_FRONTEND)
    add_subdirectory(tools/celta/build)
endif()
add_library(CELTA::std ALIAS celta_std)
install(TARGETS celta_std EXPORT CELTATargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/CELTA")
install(DIRECTORY include/std DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
        FILES_MATCHING PATTERN "*.h" PATTERN "testing.h" EXCLUDE)

if(CELTA_BUILD_TESTING)
    add_library(CELTA::testing ALIAS celta_testing)
    install(TARGETS celta_testing EXPORT CELTATargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    install(FILES include/std/testing.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/std")
endif()

if(NOT PROJECT_IS_TOP_LEVEL)
    celta_consumer(celta_std)
endif()

# El paquete exporta CELTA::std y, si está activado, CELTA::testing.
include(CMakePackageConfigHelpers)
# Antes de la 1.0 cada versión menor puede romper programas.
write_basic_package_version_file("${PROJECT_BINARY_DIR}/CELTAConfigVersion.cmake"
    COMPATIBILITY SameMinorVersion)
install(FILES cmake/CELTAConfig.cmake cmake/CELTAClang.cmake "${PROJECT_BINARY_DIR}/CELTAConfigVersion.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/CELTA")
install(EXPORT CELTATargets NAMESPACE CELTA::
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/CELTA")

if(CELTA_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()
if(PROJECT_IS_TOP_LEVEL AND BUILD_TESTING)
    find_package(Threads REQUIRED)
    add_subdirectory(tests)
endif()
