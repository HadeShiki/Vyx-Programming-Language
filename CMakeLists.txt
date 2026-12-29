cmake_minimum_required(VERSION 3.28)
project(vyx VERSION 0.0.1 LANGUAGES CXX C)
if(NOT MSVC)
    enable_language(ASM)
endif()

option(VYX_BACKEND_LLVM "Build LLVM IR emitter backend" OFF)
option(VYX_BUILD_TESTS "Build tests" ON)
option(VYX_BUILD_TOOLS "Build extra tools" OFF)
option(VYX_GC "Enable mark-sweep GC (0=NoGC)" ON)
option(VYX_BUILD_PGO "Enable profile-guided build (requires prior run)" OFF)
if(VYX_BUILD_PGO)
  if(MSVC)
    add_compile_options(/GENPROFILE)
    add_link_options(/LTCG)
  else()
    add_compile_options(-fprofile-generate)
    add_link_options(-fprofile-generate)
  endif()
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/permissive- /W4)
endif()

add_subdirectory(src/runtime)

add_library(vyx-core
    src/support/src/source.cpp
    src/support/src/utf8.cpp
    src/support/src/config.cpp
    src/support/src/diagnostic.cpp
    src/support/src/json.cpp
    src/support/src/toml.cpp
    src/support/src/package.cpp
    src/support/src/version.cpp
    src/frontend/src/token.cpp
    src/frontend/src/lexer.cpp
    src/frontend/src/parser.cpp
    src/frontend/src/ast_printer.cpp
    src/frontend/src/ast_fmt.cpp
    src/sema/src/type.cpp
    src/sema/src/symbol_table.cpp
    src/sema/src/semantic.cpp
    src/sema/src/ast_clone.cpp
    src/sema/src/module_resolver.cpp
    src/sema/src/module_cache.cpp
    src/ir/src/ir_printer.cpp
    src/ir/src/lowering.cpp
    src/ir/src/passes.cpp
    src/ir/src/passes_internal.cpp
    src/ir/src/fold_constants.cpp
    src/vm/src/bytecode_emitter.cpp
    src/vm/src/vm.cpp
    src/vm/src/validate.cpp
    src/vm/src/disasm.cpp
    src/vm/src/bundle.cpp
    src/llvm/src/llvm_emitter.cpp
    src/driver/src/driver_core.cpp
    src/driver/src/driver_pkg.cpp
    src/lsp/lsp.cpp
    src/lsp/lsp_dispatch.cpp
    src/lsp/lsp_features.cpp
    src/lsp/lsp_diagnostics.cpp
    src/dap/dap.cpp
)
target_include_directories(vyx-core PUBLIC
    src/support/include
    src/frontend/include
    src/sema/include
    src/ir/include
    src/vm/include
    src/llvm/include
    src/driver/include
    src/runtime/include
    src/lsp
    src/dap
)
target_compile_features(vyx-core PUBLIC cxx_std_20)
target_compile_definitions(vyx-core PUBLIC VYX_WITH_GFX=1)
target_compile_definitions(vyx-core PUBLIC VYX_GC=$<BOOL:${VYX_GC}>)
find_package(zstd CONFIG QUIET)
if(zstd_FOUND)
  target_compile_definitions(vyx-core PRIVATE VYX_HAS_ZSTD=1)
  target_link_libraries(vyx-core PRIVATE zstd::libzstd)
else()
  find_library(ZSTD_LIBRARY NAMES zstd)
  find_path(ZSTD_INCLUDE_DIR NAMES zstd.h)
  if(ZSTD_LIBRARY)
    target_compile_definitions(vyx-core PRIVATE VYX_HAS_ZSTD=1)
    target_include_directories(vyx-core PRIVATE ${ZSTD_INCLUDE_DIR})
    target_link_libraries(vyx-core PRIVATE ${ZSTD_LIBRARY})
  endif()
endif()
if(VYX_BUILD_PGO)
  if(MSVC)
    target_compile_options(vyx-core PRIVATE /GENPROFILE)
  else()
    target_compile_options(vyx-core PRIVATE -fprofile-generate)
  endif()
endif()
if(MSVC)
  target_compile_options(vyx-core PRIVATE /O2 /GL)
else()
  target_compile_options(vyx-core PRIVATE -O3 -march=native)
endif()
add_library(vyx::core ALIAS vyx-core)

find_program(OCAMLOPT_EXECUTABLE ocamlopt)
if(OCAMLOPT_EXECUTABLE)
    execute_process(
        COMMAND ${OCAMLOPT_EXECUTABLE} -where
        OUTPUT_VARIABLE OCAML_STDLIB
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if(CMAKE_HOST_WIN32 AND OCAML_STDLIB MATCHES "^/([^/]+)(/.*)?$")
        set(_ocaml_msys_prefix "/${CMAKE_MATCH_1}/")
        string(FIND "${OCAMLOPT_EXECUTABLE}" "${_ocaml_msys_prefix}" _ocaml_prefix_pos)
        if(_ocaml_prefix_pos GREATER -1)
            string(SUBSTRING "${OCAMLOPT_EXECUTABLE}" 0 ${_ocaml_prefix_pos} _ocaml_root)
            set(OCAML_STDLIB "${_ocaml_root}${OCAML_STDLIB}")
        endif()
    endif()
    add_custom_target(vyx-codegen
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/codegen
        COMMAND ${CMAKE_COMMAND} -E env "OCAMLLIB=${OCAML_STDLIB}" ${OCAMLOPT_EXECUTABLE} -o ${CMAKE_BINARY_DIR}/codegen/gen_tables ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_tables.ml
        COMMAND ${CMAKE_COMMAND} -E env "OCAMLLIB=${OCAML_STDLIB}" ${CMAKE_BINARY_DIR}/codegen/gen_tables ${CMAKE_CURRENT_SOURCE_DIR}
        COMMAND ${CMAKE_COMMAND} -E env "OCAMLLIB=${OCAML_STDLIB}" ${OCAMLOPT_EXECUTABLE} -o ${CMAKE_BINARY_DIR}/codegen/gen_ir ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_ir.ml
        COMMAND ${CMAKE_COMMAND} -E env "OCAMLLIB=${OCAML_STDLIB}" ${CMAKE_BINARY_DIR}/codegen/gen_ir ${CMAKE_CURRENT_SOURCE_DIR}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Regenerating Vyx GC layout, opcode, and IR metadata tables with OCaml"
        VERBATIM)
endif()

add_library(vyx-embedding
    src/embedding/src/embedding.cpp
)
target_include_directories(vyx-embedding PUBLIC
    src/runtime/include
)
target_link_libraries(vyx-embedding PUBLIC vyx::core vyxrt)
add_library(vyx::embedding ALIAS vyx-embedding)

if(VYX_BUILD_TESTS)
    add_executable(vyx-embed-test src/embedding/test_host.cpp)
    target_link_libraries(vyx-embed-test PRIVATE vyx::embedding)
    add_test(NAME vyx-embed-test COMMAND vyx-embed-test)
    set_tests_properties(vyx-embed-test PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

    add_executable(vyx-embed-example src/embedding/example.c)
    target_link_libraries(vyx-embed-example PRIVATE vyx::embedding)
    add_test(NAME vyx-embed-example COMMAND vyx-embed-example)
    set_tests_properties(vyx-embed-example PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

add_executable(vyx src/main.cpp)
target_link_libraries(vyx PRIVATE vyx::core vyxrt)
if(VYX_BUILD_PGO)
  if(MSVC)
    target_link_options(vyx PRIVATE /LTCG)
  else()
    target_compile_options(vyx PRIVATE -fprofile-generate)
    target_link_options(vyx PRIVATE -fprofile-generate)
  endif()
endif()

if(VYX_BACKEND_LLVM)
    find_package(LLVM CONFIG QUIET)
    if(NOT LLVM_FOUND)
        message(WARNING "VYX_BACKEND_LLVM is ON but LLVM was not found. Install llvm-core via vcpkg. The built-in LLVM IR text emitter remains available via --emit-llvm.")
    else()
        message(STATUS "LLVM ${LLVM_PACKAGE_VERSION} found")
    endif()
endif()

if(VYX_BUILD_TESTS)
    enable_testing()
    add_executable(vyx-tests     tests/test_main.cpp
    tests/lexer_test.cpp
    tests/parser_test.cpp
    tests/module_test.cpp
    tests/pkg_manifest_test.cpp
    tests/stdlib_test.cpp
    tests/stdlib_api_test.cpp
    tests/sema_test.cpp
    tests/gc_test.cpp
    tests/passes_test.cpp
    tests/llvm_test.cpp
    tests/disasm_test.cpp
    tests/validate_test.cpp
    tests/conformance_test.cpp
    tests/native_parity_test.cpp
    tests/integration_test.cpp
    tests/concurrency_test.cpp
    tests/selfhost_test.cpp
    tests/selfhost_parity_test.cpp
    tests/memory_stress_test.cpp)
    target_link_libraries(vyx-tests PRIVATE vyx::core vyxrt)
    target_compile_definitions(vyx-tests PRIVATE
        VYX_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib"
        VYX_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME vyx-tests COMMAND vyx-tests)
    set_tests_properties(vyx-tests PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    # Build the language-level FFI test library so the FFI test can dlopen it.
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/tests/ffi/ffi_lib.dll
        COMMAND ${CMAKE_C_COMPILER} -shared -O2
                -o ${CMAKE_CURRENT_SOURCE_DIR}/tests/ffi/ffi_lib.dll
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/ffi/ffi_lib.c
        VERBATIM)
    add_custom_target(ffi_lib_dll ALL
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/ffi/ffi_lib.dll)
    add_dependencies(vyx-tests ffi_lib_dll)
    add_test(NAME hello-vm COMMAND vyx run ${CMAKE_CURRENT_SOURCE_DIR}/examples/hello.vyx)
    set_tests_properties(hello-vm PROPERTIES PASS_REGULAR_EXPRESSION "42")
endif()

# Minimal standalone runner: VM + runtime only (no compiler/frontend/driver).
add_executable(vyx-run
    src/vm/src/vm.cpp
    src/vm/src/bundle.cpp
    src/vm/src/validate.cpp
    src/ir/src/ir_printer.cpp
    src/runner/main.cpp
)
target_include_directories(vyx-run PRIVATE
    src/vm/include
    src/ir/include
    src/runtime/include
    src/support/include
)
target_compile_definitions(vyx-run PRIVATE VYX_GC=$<BOOL:${VYX_GC}>)
list(APPEND CMAKE_LIBRARY_PATH ${CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES})
set(_vyx_run_suffixes ${CMAKE_FIND_LIBRARY_SUFFIXES})
set(CMAKE_FIND_LIBRARY_SUFFIXES .a)
find_library(VYXZ_STATIC_ZSTD NAMES zstd)
set(CMAKE_FIND_LIBRARY_SUFFIXES ${_vyx_run_suffixes})
if(VYXZ_STATIC_ZSTD)
    target_compile_definitions(vyx-run PRIVATE VYX_HAS_ZSTD=1)
    target_link_libraries(vyx-run PRIVATE ${VYXZ_STATIC_ZSTD})
elseif(zstd_FOUND)
    target_compile_definitions(vyx-run PRIVATE VYX_HAS_ZSTD=1)
    target_link_libraries(vyx-run PRIVATE zstd::libzstd)
elseif(ZSTD_LIBRARY)
    target_compile_definitions(vyx-run PRIVATE VYX_HAS_ZSTD=1)
    target_include_directories(vyx-run PRIVATE ${ZSTD_INCLUDE_DIR})
    target_link_libraries(vyx-run PRIVATE ${ZSTD_LIBRARY})
endif()
target_link_libraries(vyx-run PRIVATE vyxrt)
if(NOT MSVC)
    target_compile_options(vyx-run PRIVATE -O3)
    target_link_options(vyx-run PRIVATE -static)
endif()
