include("${PROJECT_SOURCE_DIR}/cmake/CELTANative.cmake")

set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
add_library(celta_std STATIC
    binary.c collections.c io.c memory.c numbers.c task.c text.c utf8.c)
if(APPLE OR CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android)$")
    target_sources(celta_std PRIVATE descriptor.c direct.c queue.c shared_memory.c threads.c virtual_arena.c)
    # El cambio de pila está escrito para estas dos arquitecturas.
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64|x86_64|AMD64)$")
        target_sources(celta_std PRIVATE loop.c)
    endif()
endif()
set_target_properties(celta_std PROPERTIES EXPORT_NAME std POSITION_INDEPENDENT_CODE ON)
target_compile_features(celta_std PUBLIC c_std_23)
target_include_directories(celta_std PUBLIC
    "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
if(celta_sanitize)
    target_link_options(celta_std PUBLIC ${celta_sanitize})
endif()
celta_native(celta_std)

if(CELTA_BUILD_TESTING)
    add_library(celta_testing STATIC testing.c)
    set_target_properties(celta_testing PROPERTIES EXPORT_NAME testing POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(celta_testing PUBLIC celta_std)
    celta_native(celta_testing)
endif()

# Un programa con ASan o TSan enlaza una de estas. La normal oculta errores al primero y hace que
# el segundo vea carreras que no existen.
if(CELTA_BUILD_TESTING AND NOT celta_sanitize)
    foreach(library IN ITEMS std testing)
        get_target_property(sources celta_${library} SOURCES)
        foreach(sanitizer IN ITEMS address thread)
            set(target celta_${library}_${sanitizer})
            set(flags -fsanitize=${sanitizer} -fno-omit-frame-pointer)
            if(sanitizer STREQUAL "address")
                list(APPEND flags -fsanitize=undefined)
            endif()
            add_library(${target} STATIC ${sources})
            set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON
                OUTPUT_NAME celta_${library}.${sanitizer})
            target_compile_options(${target} PRIVATE ${flags})
            target_link_libraries(${target} PRIVATE celta_std)
            celta_native(${target})
            install(FILES "$<TARGET_FILE:${target}>" DESTINATION "${CMAKE_INSTALL_LIBDIR}")
        endforeach()
    endforeach()
endif()
