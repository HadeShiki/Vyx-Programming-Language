add_library(vyxrt STATIC
    src/alloc.c
    src/os.c
    src/runtime.c
    src/gc.c
    src/llvm_helpers.c
    src/gfx/gfx.c
    src/gfx/2d/gfx_2d.c
    src/gfx/3d/gfx_3d.c
    src/gfx/software/software_backend.c
    src/gfx/d3d11/d3d11_backend.c
    src/gfx/vulkan/vulkan_backend.c
)
target_include_directories(vyxrt PUBLIC include)
if(DEFINED ENV{VULKAN_SDK})
    target_include_directories(vyxrt PRIVATE "$ENV{VULKAN_SDK}/Include")
    target_link_directories(vyxrt PUBLIC "$ENV{VULKAN_SDK}/Lib")
endif()
target_compile_definitions(vyxrt PUBLIC VYX_GC=$<BOOL:${VYX_GC}>)
if(NOT MSVC AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    target_sources(vyxrt PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../arch/x86_64/vyx_kernels.S)
    target_compile_definitions(vyxrt PRIVATE VYX_X86_64_ASM)
endif()
if(WIN32)
    target_link_libraries(vyxrt PUBLIC kernel32 ws2_32 d3d11 dxgi d3dcompiler user32 gdi32 dxguid vulkan-1)
else()
    target_link_libraries(vyxrt PUBLIC m ${CMAKE_DL_LIBS})
endif()
set_target_properties(vyxrt PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)