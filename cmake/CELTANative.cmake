# Compila y enlaza este directorio en Celta. El proyecto se configura con Clang antes de
# que exista celta, así que aquí se sustituye el compilador de las reglas de CMake.
if(CELTA_BUILD_FRONTEND)
    set(celta_driver "${PROJECT_BINARY_DIR}/${CMAKE_INSTALL_BINDIR}/celta")
    foreach(rule IN ITEMS COMPILE_OBJECT LINK_EXECUTABLE)
        string(REPLACE "<CMAKE_C_COMPILER>" "\"${celta_driver}\" cc"
            CMAKE_C_${rule} "${CMAKE_C_${rule}}")
    endforeach()
endif()

# El frontend cambia los objetos: hay que rehacerlos con él.
function(celta_native target)
    target_compile_options(${target} PRIVATE -fcelta)
    if(CELTA_BUILD_FRONTEND)
        add_dependencies(${target} celta)
        get_target_property(sources ${target} SOURCES)
        set_property(SOURCE ${sources} APPEND PROPERTY OBJECT_DEPENDS "${celta_driver}"
            "${PROJECT_BINARY_DIR}/${CMAKE_INSTALL_LIBEXECDIR}/celta-compiler")
    endif()
endfunction()
