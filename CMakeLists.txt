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
    src/support/source.cpp
    src/support/utf8.cpp
    src/support/config.cpp
    src/support/diagnostic.cpp
    src/support/version.cpp
    src/frontend/token.cpp
    src/frontend/lexer.cpp
    src/frontend/parser.cpp
    src/frontend/ast_printer.cpp
    src/sema/type.cpp
    src/sema/symbol_table.cpp
    src/sema/semantic.cpp
    src/sema/module_resolver.cpp
    src/ir/ir_printer.cpp
    src/ir/lowering.cpp
    src/backend/vm/bytecode_emitter.cpp
    src/backend/vm/vm.cpp
    src/backend/vm/bundle.cpp
    src/backend/llvm/llvm_emitter.cpp
    src/driver/driver.cpp
)
target_include_directories(vyx-core PUBLIC include src runtime)
target_compile_features(vyx-core PUBLIC cxx_std_20)
add_library(vyx::core ALIAS vyx-core)

add_executable(vyx src/driver/main.cpp)
target_link_libraries(vyx PRIVATE vyx::core vyxrt)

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
    tests/module_test.cpp)
    target_link_libraries(vyx-tests PRIVATE vyx::core)
    add_test(NAME vyx-tests COMMAND vyx-tests)
    add_test(NAME hello-vm COMMAND vyx run ${CMAKE_CURRENT_SOURCE_DIR}/examples/hello.vyx)
    set_tests_properties(hello-vm PROPERTIES PASS_REGULAR_EXPRESSION "42")
endif()
