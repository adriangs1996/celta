add_executable(celta-compiler lsp.cpp analysis.cpp process.cpp project.cpp database.cpp format/format.cpp
    "${PROJECT_SOURCE_DIR}/compiler/driver/compiler.cpp"
    "${PROJECT_SOURCE_DIR}/compiler/driver/link.cpp")
target_link_libraries(celta-compiler PRIVATE celta-frontend LLVMSupportLSP)
if(APPLE)
    target_link_options(celta-compiler PRIVATE "-fuse-ld=${celta_llvm_root}/bin/ld64.lld"
        "-Wl,-dead_strip,$<IF:$<CONFIG:Debug>,--lto-O0,--lto-O2>,$<IF:$<CONFIG:Debug>,--lto-CGO0,--lto-CGO2>,$<IF:$<CONFIG:Debug>,--icf=none,--icf=safe>,-cache_path_lto,${CMAKE_CURRENT_BINARY_DIR}/cache")
    if(CELTA_PGO_MODE STREQUAL "GENERATE")
        target_link_options(celta-compiler PRIVATE "-Wl,--cs-profile-generate")
    elseif(CELTA_PGO_MODE STREQUAL "USE")
        target_link_options(celta-compiler PRIVATE
            "-Wl,--cs-profile-path=${CELTA_PGO_PROFILE},--irpgo-profile=${CELTA_PGO_PROFILE},--bp-startup-sort=function,--no-pgo-warn-mismatch")
    endif()
else()
    target_link_options(celta-compiler PRIVATE "-fuse-ld=${celta_llvm_root}/bin/ld.lld"
        "-Wl,--gc-sections,$<IF:$<CONFIG:Debug>,--lto-O0,--lto-O2>")
    if(CELTA_PGO_MODE STREQUAL "GENERATE")
        target_link_options(celta-compiler PRIVATE "-Wl,--lto-cs-profile-generate")
    elseif(CELTA_PGO_MODE STREQUAL "USE")
        target_link_options(celta-compiler PRIVATE "-Wl,--lto-cs-profile-file=${CELTA_PGO_PROFILE}")
    endif()
endif()
set_target_properties(celta-compiler PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/${CMAKE_INSTALL_LIBEXECDIR}")

add_executable(celta main.cpp init.cpp database.cpp format/format.cpp)
add_dependencies(celta celta-compiler)
set_target_properties(celta PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/${CMAKE_INSTALL_BINDIR}")
target_include_directories(celta SYSTEM PRIVATE ${clang_headers})
target_compile_features(celta PRIVATE cxx_std_23)
target_compile_definitions(celta PRIVATE CELTA_LIBEXEC_DIR="${CMAKE_INSTALL_LIBEXECDIR}"
    CELTA_VERSION="${PROJECT_VERSION}")
target_compile_options(celta PRIVATE $<$<CONFIG:Debug>:-O2>)
if(NOT LLVM_ENABLE_RTTI)
    target_compile_options(celta PRIVATE -fno-rtti)
endif()
if(NOT LLVM_ENABLE_EH)
    target_compile_options(celta PRIVATE -fno-exceptions)
endif()
target_link_libraries(celta PRIVATE clangFormat)
if(APPLE)
    target_link_options(celta PRIVATE "-fuse-ld=${celta_llvm_root}/bin/ld64.lld"
        "-Wl,-dead_strip,--lto-O2,-cache_path_lto,${CMAKE_CURRENT_BINARY_DIR}/format-cache")
else()
    target_link_options(celta PRIVATE "-fuse-ld=${celta_llvm_root}/bin/ld.lld" "-Wl,--gc-sections")
endif()
install(TARGETS celta RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(TARGETS celta-compiler RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}")
# The language server works without the SDK.
set(builtin_headers "${celta_llvm_root}/lib/clang/${LLVM_VERSION_MAJOR}/include")
if(NOT EXISTS "${builtin_headers}/stddef.h")
    message(FATAL_ERROR "Celta: faltan las cabeceras internas de Clang en ${builtin_headers}")
endif()
file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/share/celta/clang")
file(CREATE_LINK "${builtin_headers}" "${PROJECT_BINARY_DIR}/share/celta/clang/include" SYMBOLIC)
install(DIRECTORY "${builtin_headers}/" DESTINATION share/celta/clang/include)
option(CELTA_BUNDLE_SDK "Instalar la parte del SDK de LLVM que necesita celta cc" OFF)
if(CELTA_BUNDLE_SDK)
    set(sdk share/celta/llvm)
    set(programs llvm-ar)
    set(links "llvm-ar|bin/llvm-ranlib"
        "../../../../clang/include|lib/clang/${LLVM_VERSION_MAJOR}/include")
    if(APPLE)
        install(FILES "${celta_llvm_root}/lib/libLTO.dylib" DESTINATION ${sdk}/lib)
    else()
        list(APPEND programs lld)
        list(APPEND links "lld|bin/ld.lld")
    endif()
    foreach(program IN LISTS programs)
        file(REAL_PATH "${celta_llvm_root}/bin/${program}" file)
        install(PROGRAMS "${file}" DESTINATION ${sdk}/bin RENAME ${program})
    endforeach()
    install(DIRECTORY "${celta_llvm_root}/lib/clang/${LLVM_VERSION_MAJOR}/lib"
        DESTINATION ${sdk}/lib/clang/${LLVM_VERSION_MAJOR} USE_SOURCE_PERMISSIONS)
    # celta comprueba la revisión en esta cabecera.
    install(FILES "${celta_llvm_root}/include/llvm/Support/VCSRevision.h"
        DESTINATION ${sdk}/include/llvm/Support)
    foreach(link IN LISTS links)
        string(REPLACE "|" ";" link "${link}")
        list(GET link 0 original)
        list(GET link 1 name)
        install(CODE "file(CREATE_LINK \"${original}\"
            \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${sdk}/${name}\" SYMBOLIC)")
    endforeach()
endif()
# Lo que usan los proyectos y copia celta init.
install(FILES "${PROJECT_SOURCE_DIR}/cmake/Celta.cmake" DESTINATION share/celta/cmake)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/cmake/init" DESTINATION share/celta)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/skills" DESTINATION share/celta)
install(FILES "${PROJECT_SOURCE_DIR}/CELTA-design.md" "${PROJECT_SOURCE_DIR}/docs/std.md"
    "${PROJECT_SOURCE_DIR}/docs/contratos.md" "${PROJECT_SOURCE_DIR}/docs/io.md"
    "${PROJECT_SOURCE_DIR}/docs/interfaz-y-codigo.md" DESTINATION share/celta/docs)

file(GLOB headers CONFIGURE_DEPENDS RELATIVE "${PROJECT_SOURCE_DIR}/include"
    "${PROJECT_SOURCE_DIR}/include/std/*.h")
foreach(header IN LISTS headers)
    if(NOT CELTA_BUILD_TESTING AND header MATCHES "/testing[.]h$")
        file(REMOVE "${PROJECT_BINARY_DIR}/include/${header}")
        continue()
    endif()
    configure_file("${PROJECT_SOURCE_DIR}/include/${header}"
                   "${PROJECT_BINARY_DIR}/include/${header}" COPYONLY)
endforeach()

if(PROJECT_IS_TOP_LEVEL AND BUILD_TESTING)
    add_executable(celta-session "${PROJECT_SOURCE_DIR}/tests/celta/session.cpp")
    target_link_libraries(celta-session PRIVATE celta-frontend)
    if(APPLE)
        target_link_options(celta-session PRIVATE "-fuse-ld=${celta_llvm_root}/bin/ld64.lld"
            "-Wl,-dead_strip,--lto-O0,--lto-CGO0,-cache_path_lto,${CMAKE_CURRENT_BINARY_DIR}/session-cache")
    else()
        target_link_options(celta-session PRIVATE "-fuse-ld=${celta_llvm_root}/bin/ld.lld"
            "-Wl,--gc-sections,--lto-O0")
    endif()
    add_test(NAME celta.frontend.B-02 COMMAND celta-session --dialect)
    add_test(NAME celta.frontend.F-02 COMMAND celta-session)
    add_test(NAME celta.frontend.Q-01 COMMAND celta-session --recovery)
    set_tests_properties(celta.frontend.B-02 celta.frontend.F-02 celta.frontend.Q-01 PROPERTIES TIMEOUT 30)
    function(celta_test id script)
        add_test(NAME celta.frontend.${id} COMMAND sh "${PROJECT_SOURCE_DIR}/tests/celta/${script}.sh"
            "$<TARGET_FILE:celta>" "${CMAKE_C_COMPILER}" "${PROJECT_SOURCE_DIR}" ${ARGN})
        set_tests_properties(celta.frontend.${id} PROPERTIES TIMEOUT 60
            ENVIRONMENT "CELTA_STD=$<TARGET_FILE:celta_std>;CELTA_CACHE_DIR=${PROJECT_BINARY_DIR}/cache")
    endfunction()
    foreach(case driver verify panel identity span duplex separate namespaces ir)
        celta_test(B-01.${case} check ${case})
    endforeach()
    celta_test(D-01 driver)
    celta_test(F-01 client init/zero.c init/invalid.c)
    celta_test(D-02 options)
    celta_test(F-03 client grammar/names.c grammar/invalid.c)
    celta_test(F-04 warnings)
    celta_test(V-01 strict)
    celta_test(N-01 client namespaces/reopen.c namespaces/invalid.c namespaces/enums.c namespaces/invalid-enums.c)
    celta_test(G-01 client types/pair.c types/invalid.c types/invalid-layouts.c types/invalid-generics.c types/invalid-impls.c types/invalid-impl-headers.c)
    celta_test(N-02 client namespaces/qualified.c namespaces/invalid-lookup.c namespaces/edges.c namespaces/invalid-edges.c)
    celta_test(N-03 client namespaces/nested.c namespaces/shadow.c namespaces/state.c namespaces/tags.c namespaces/invalid-nested.c namespaces/invalid-state.c namespaces/invalid-tags.c namespaces/invalid-types.c)
    celta_test(G-02 deduce)
    celta_test(G-03 client table/layout.c table/invalid.c)
    celta_test(H-01 interface)
    celta_test(H-02 internal)
    celta_test(H-03 separate)
    celta_test(H-04 separate-link)
    celta_test(H-05 results)
    set_tests_properties(celta.frontend.H-03 celta.frontend.H-04 PROPERTIES TIMEOUT 180)
    celta_test(I-01 client contracts/alias.c contracts/invalid.c contracts/invalid-interfaces.c)
    celta_test(M-01 client methods/nested.c methods/invalid.c methods/concrete.c methods/invalid-concrete.c methods/type.c methods/invalid-type.c methods/braces.c methods/invalid-braces.c)
    celta_test(M-02 client table/find.c table/invalid-find.c)
    celta_test(I-02 client contracts/independent.c contracts/invalid-bounds.c contracts/edges.c contracts/invalid-edges.c)
    celta_test(FU-01 client futures/edges.c futures/invalid.c)
    celta_test(FU-02 coverage)
    celta_test(C23-01 client c23/features.c)
    celta_test(A-01 link)
    celta_test(I-03 effects)
    celta_test(I-04 client contracts/generic.c contracts/invalid-generic.c)
    celta_test(I-05 impl)
    celta_test(DG-01 debug)
    celta_test(CG-01 codegen)
    celta_test(V-02 abi)
    celta_test(D-03 cc)
    celta_test(D-04 workflow)
    celta_test(P-01 platform)
    celta_test(P-02 package "${PROJECT_BINARY_DIR}")
    celta_test(T-01 cmake "${PROJECT_BINARY_DIR}")
    set_tests_properties(celta.frontend.T-01 PROPERTIES TIMEOUT 240)
    celta_test(T-03 project "${PROJECT_BINARY_DIR}")
    set_tests_properties(celta.frontend.T-03 PROPERTIES TIMEOUT 240)
    celta_test(T-02 module "${PROJECT_BINARY_DIR}" "${CMAKE_INSTALL_LIBDIR}")
    celta_test(L-01 editor "${PROJECT_BINARY_DIR}" "${CMAKE_INSTALL_DATADIR}")
    celta_test(V-03 handoff "${PROJECT_BINARY_DIR}" "${CMAKE_INSTALL_LIBDIR}" "$<BOOL:${CELTA_BUILD_TESTING}>")
    set_tests_properties(celta.frontend.V-03 PROPERTIES TIMEOUT 150)
    celta_test(FM-01 format)
    file(GLOB formatted_sources CONFIGURE_DEPENDS
        "${PROJECT_SOURCE_DIR}/examples/*.[ch]"
        "${PROJECT_SOURCE_DIR}/cmake/init/*.c"
        "${PROJECT_SOURCE_DIR}/src/std/*.[ch]"
        "${PROJECT_SOURCE_DIR}/include/std/*.h"
        "${PROJECT_SOURCE_DIR}/tests/*.c"
        "${PROJECT_SOURCE_DIR}/tests/consumer/*.[ch]"
        "${PROJECT_SOURCE_DIR}/tests/celta/*.c"
        "${PROJECT_SOURCE_DIR}/tests/celta/*.h"
        "${PROJECT_SOURCE_DIR}/tests/celta/std/*.c")
    add_test(NAME celta.frontend.FM-02 COMMAND celta format --check ${formatted_sources})
    set_tests_properties(celta.frontend.FM-02 PROPERTIES TIMEOUT 60)
    if(CELTA_HOST_SANITIZERS)
        # LLVM precompilado comparte slabs sin las anotaciones ASan del compilador.
        get_property(frontend_tests DIRECTORY PROPERTY TESTS)
        set_property(TEST ${frontend_tests} APPEND PROPERTY
            ENVIRONMENT "ASAN_OPTIONS=allow_user_poisoning=0")
    endif()
endif()
