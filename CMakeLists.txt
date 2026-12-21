cmake_minimum_required(VERSION 3.28)
project(vyx VERSION 0.1.0 LANGUAGES CXX C)

option(VYX_BACKEND_LLVM "Build LLVM IR emitter backend" OFF)
option(VYX_BUILD_TESTS "Build tests" ON)
option(VYX_BUILD_TOOLS "Build extra tools" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/permissive- /W4)
endif()

add_subdirectory(runtime)

add_library(vyx-core
    support/src/source.cpp
    support/src/utf8.cpp
    support/src/config.cpp
    support/src/diagnostic.cpp
    support/src/json.cpp
    support/src/toml.cpp
    support/src/version.cpp
    frontend/src/token.cpp
    frontend/src/lexer.cpp
    frontend/src/parser.cpp
    frontend/src/ast_printer.cpp
    sema/src/type.cpp
    sema/src/symbol_table.cpp
    sema/src/semantic.cpp
    sema/src/module_resolver.cpp
    ir/src/ir_printer.cpp
    ir/src/lowering.cpp
    ir/src/passes.cpp
    vm/src/bytecode_emitter.cpp
    vm/src/vm.cpp
    vm/src/gc.cpp
    vm/src/validate.cpp
    vm/src/disasm.cpp
    vm/src/bundle.cpp
    llvm/src/llvm_emitter.cpp
    driver/src/driver.cpp
    lsp/lsp.cpp
    dap/dap.cpp
)
target_include_directories(vyx-core PUBLIC
    support/include
    frontend/include
    sema/include
    ir/include
    vm/include
    llvm/include
    driver/include
    runtime
    runtime/include
    lsp
    dap
)
target_compile_features(vyx-core PUBLIC cxx_std_20)
target_compile_definitions(vyx-core PRIVATE "VYX_RT_LIB_DIR=$<TARGET_FILE_DIR:vyxrt>")
add_library(vyx::core ALIAS vyx-core)

add_library(vyx-embedding
    embedding/src/embedding.cpp
)
target_include_directories(vyx-embedding PUBLIC
    runtime/include
)
target_link_libraries(vyx-embedding PRIVATE vyx::core vyxrt)
add_library(vyx::embedding ALIAS vyx-embedding)

if(VYX_BUILD_TESTS)
    add_executable(vyx-embed-test embedding/test_host.cpp)
    target_link_libraries(vyx-embed-test PRIVATE vyx::embedding)
    add_test(NAME vyx-embed-test COMMAND vyx-embed-test)
    set_tests_properties(vyx-embed-test PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

    add_executable(vyx-embed-example embedding/example.c)
    target_link_libraries(vyx-embed-example PRIVATE vyx::embedding)
    add_test(NAME vyx-embed-example COMMAND vyx-embed-example)
    set_tests_properties(vyx-embed-example PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

add_executable(vyx driver/src/main.cpp)
target_link_libraries(vyx PRIVATE vyx::core vyxrt)
if(WIN32)
    target_compile_definitions(vyx PRIVATE "VYX_RT_RS_LIB=\"${VYX_RT_RS_MSVC_LIB}\"")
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
    tests/stdlib_test.cpp
    tests/sema_test.cpp
    tests/gc_test.cpp
    tests/passes_test.cpp
    tests/llvm_test.cpp
    tests/disasm_test.cpp
    tests/validate_test.cpp
    tests/conformance_test.cpp
    tests/native_parity_test.cpp
    tests/integration_test.cpp
    tests/memory_stress_test.cpp)
    target_link_libraries(vyx-tests PRIVATE vyx::core vyxrt)
    target_compile_definitions(vyx-tests PRIVATE
        VYX_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib"
        VYX_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
        "VYX_RT_LIB_NAME=\"${VYX_RT_RS_LIB_NAME}\""
        "VYX_RT_LIB_DIR=$<TARGET_FILE_DIR:vyxrt>")
    add_test(NAME vyx-tests COMMAND vyx-tests)
    set_tests_properties(vyx-tests PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME hello-vm COMMAND vyx run ${CMAKE_CURRENT_SOURCE_DIR}/examples/hello.vyx)
    set_tests_properties(hello-vm PROPERTIES PASS_REGULAR_EXPRESSION "42")
endif()
