find_program(CARGO_EXECUTABLE cargo)
if(NOT CARGO_EXECUTABLE)
    message(FATAL_ERROR "cargo not found; cannot build Rust runtime")
endif()

set(RUNTIME_RS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../runtime-rs)
set(RUNTIME_RS_LIB ${CMAKE_CURRENT_BINARY_DIR}/libvyx_rt.a)

add_custom_command(
    OUTPUT ${RUNTIME_RS_LIB}
    COMMAND ${CARGO_EXECUTABLE} build --release --target x86_64-pc-windows-gnu
    COMMAND ${CMAKE_COMMAND} -E copy ${RUNTIME_RS_DIR}/target/x86_64-pc-windows-gnu/release/libvyx_rt.a ${RUNTIME_RS_LIB}
    WORKING_DIRECTORY ${RUNTIME_RS_DIR}
    DEPENDS ${RUNTIME_RS_DIR}/Cargo.toml ${RUNTIME_RS_DIR}/src/lib.rs
    COMMENT "Building Rust runtime staticlib"
    VERBATIM
)

add_custom_target(vyx_rt_build ALL DEPENDS ${RUNTIME_RS_LIB})

add_library(vyxrt STATIC
    alloc.c
    os.c
    llvm_helpers.cpp
)
target_include_directories(vyxrt PUBLIC .)
add_dependencies(vyxrt vyx_rt_build)
target_link_libraries(vyxrt PRIVATE ${RUNTIME_RS_LIB})
if(WIN32)
    target_link_libraries(vyxrt PRIVATE kernel32 ws2_32)
endif()

set_target_properties(vyxrt PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
)
