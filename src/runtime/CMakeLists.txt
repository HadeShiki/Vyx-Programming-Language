find_program(CARGO_EXECUTABLE cargo)
find_program(RUSTC_EXECUTABLE rustc)
if(NOT CARGO_EXECUTABLE OR NOT RUSTC_EXECUTABLE)
    message(FATAL_ERROR "cargo/rustc not found; cannot build Rust runtime")
endif()

execute_process(
    COMMAND ${RUSTC_EXECUTABLE} -vV
    OUTPUT_VARIABLE RUSTC_VERSION_OUTPUT
    OUTPUT_STRIP_TRAILING_WHITESPACE
)
string(REGEX MATCH "host: ([^\n\r]+)" _ "${RUSTC_VERSION_OUTPUT}")
set(RUSTC_HOST_TARGET "${CMAKE_MATCH_1}")

if(RUSTC_HOST_TARGET MATCHES "windows-msvc")
    set(RUNTIME_RS_LIB_NAME vyx_rt.lib)
else()
    set(RUNTIME_RS_LIB_NAME libvyx_rt.a)
endif()

set(RUNTIME_RS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../runtime-rs)
set(RUNTIME_RS_LIB ${CMAKE_CURRENT_BINARY_DIR}/${RUNTIME_RS_LIB_NAME})
set(RUNTIME_RS_BUILT_LIB ${RUNTIME_RS_DIR}/target/release/${RUNTIME_RS_LIB_NAME})

add_custom_command(
    OUTPUT ${RUNTIME_RS_LIB}
    COMMAND ${CARGO_EXECUTABLE} build --release
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${RUNTIME_RS_BUILT_LIB} ${RUNTIME_RS_LIB}
    WORKING_DIRECTORY ${RUNTIME_RS_DIR}
    DEPENDS ${RUNTIME_RS_DIR}/Cargo.toml ${RUNTIME_RS_DIR}/src/lib.rs
    COMMENT "Building Rust runtime staticlib for ${RUSTC_HOST_TARGET}"
    VERBATIM
)

add_custom_target(vyx_rt_build ALL DEPENDS ${RUNTIME_RS_LIB})

if(WIN32)
    set(VYX_RT_RS_MSVC_LIB ${RUNTIME_RS_LIB} PARENT_SCOPE)
endif()
set(VYX_RT_RS_LIB_NAME ${RUNTIME_RS_LIB_NAME} PARENT_SCOPE)

add_library(vyxrt STATIC
    alloc.c
    os.c
    gc.cpp
    llvm_helpers.cpp
    gfx_d3d11.cpp
)
target_include_directories(vyxrt PUBLIC . include)
if(NOT MSVC AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    target_sources(vyxrt PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../arch/x86_64/vyx_kernels.S)
    target_compile_definitions(vyxrt PRIVATE VYX_X86_64_ASM)
endif()
add_dependencies(vyxrt vyx_rt_build)
target_link_libraries(vyxrt PRIVATE ${RUNTIME_RS_LIB})
if(WIN32)
    target_link_libraries(vyxrt PRIVATE kernel32 ws2_32 d3d11 dxgi d3dcompiler user32 gdi32)
endif()

set_target_properties(vyxrt PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
)
