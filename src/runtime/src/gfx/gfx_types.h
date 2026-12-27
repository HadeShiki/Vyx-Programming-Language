#pragma once

#include "gfx.h"

#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdint.h>
#include <stddef.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#else
#include <dlfcn.h>
#include <time.h>
#endif

enum {
    kBackendSoftware = 1,
    kBackendD3d11 = 2,
    kBackendVulkan = 3,
    kUiBatchCapacity = 4096,
    kInstanceBatchCapacity = 4096,
    kGfxKeyLeft = 128,
    kGfxKeyRight,
    kGfxKeyUp,
    kGfxKeyDown,
    kGfxKeySpace,
    kGfxKeyEnter,
    kGfxKeyEscape,
    kGfxKeyShift,
    kGfxKeyCtrl,
    kGfxKeyAlt,
    kGfxKeyTab,
    kGfxKeyBackspace,
    kGfxKeyDelete,
    kGfxKeyHome,
    kGfxKeyEnd,
    kGfxKeyPageUp,
    kGfxKeyPageDown,
    kGfxKeyInsert,
    kGfxKeyF1,
    kGfxKeyF12 = kGfxKeyF1 + 11,
    kGfxKeyMouseLeft,
    kGfxKeyMouseRight,
    kGfxKeyMouseMiddle,
    kGfxKeyCount = 256,
};

typedef struct Vertex {
    float values[8];
} Vertex;

typedef struct MeshData {
    Vertex* vertices;
    uint32_t* indices;
    size_t vertex_count;
    size_t index_count;
} MeshData;

typedef struct Material {
    float color[3];
    int unlit;
    int used;
} Material;

typedef struct Camera {
    double fov_degrees;
    double near_plane;
    double far_plane;
    double eye[3];
    double target[3];
} Camera;

typedef struct Mat4 {
    float m[16];
} Mat4;

typedef struct DrawConstants {
    float world_view_proj[16];
    float material_color[4];
    float light_dir[4];
    float light_color[4];
} DrawConstants;

typedef struct Vec3 {
    double x;
    double y;
    double z;
} Vec3;

typedef struct ClipVertex {
    float x;
    float y;
    float z;
    float w;
    float r;
    float g;
    float b;
} ClipVertex;

typedef struct ScreenVertex {
    float x;
    float y;
    float z;
    float r;
    float g;
    float b;
} ScreenVertex;

typedef struct InstanceData {
    float model[16];
    float color[4];
} InstanceData;

#if defined(_WIN32)
typedef struct GpuMesh {
    ID3D11Buffer* vertex_buffer;
    ID3D11Buffer* index_buffer;
    UINT index_count;
    int mesh_handle;
    int used;
} GpuMesh;
#endif

typedef struct SdlPresenter SdlPresenter;

typedef struct GfxBackend GfxBackend;

typedef struct GfxApp {
    int backend;
    int width;
    int height;
    int open;
    double start_time;
    double last_frame_time;
    double delta_time;
    double light_dir[3];
    double light_color[3];
    double mouse_x;
    double mouse_y;
    double mouse_delta_x;
    double mouse_delta_y;
    int mouse_initialized;
    unsigned char key_down[kGfxKeyCount];
    unsigned char key_prev[kGfxKeyCount];
    int unit_cube_mesh;
    uint8_t* pixels;
    float* depth;
    SdlPresenter* presenter;
#if defined(_WIN32)
    HWND hwnd;
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    IDXGISwapChain* swap_chain;
    ID3D11RenderTargetView* rtv;
    ID3D11DepthStencilView* dsv;
    ID3D11DepthStencilState* depth_state;
    ID3D11DepthStencilState* depth_state_2d;
    ID3D11RasterizerState* rasterizer_state;
    ID3D11VertexShader* vertex_shader;
    ID3D11VertexShader* vertex_shader_instanced;
    ID3D11PixelShader* pixel_shader;
    ID3D11PixelShader* pixel_shader_unlit;
    ID3D11PixelShader* pixel_shader_flat;
    ID3D11PixelShader* pixel_shader_instanced;
    ID3D11InputLayout* input_layout;
    ID3D11InputLayout* input_layout_instanced;
    ID3D11Buffer* constant_buffer;
    ID3D11Buffer* ui_vertex_buffer;
    Vertex* ui_batch;
    size_t ui_batch_count;
    ID3D11Buffer* instance_buffer;
    InstanceData* instance_batch;
    size_t instance_count;
    int instance_mesh_handle;
    int instance_camera_handle;
    GpuMesh* gpu_meshes;
    size_t gpu_mesh_count;
    size_t gpu_mesh_capacity;
#endif
    const GfxBackend* ops;
    void* vk_state;
} GfxApp;

static const double kPi = 3.14159265358979323846;

typedef struct MeshBuilder {
    float* vertices;
    uint32_t* indices;
    size_t vertex_count;
    size_t index_count;
    size_t vertex_capacity;
    size_t index_capacity;
    int failed;
} MeshBuilder;

typedef struct SdlApi {
    void* library;
    int (*init)(uint32_t flags);
    void (*quit)(void);
    void* (*create_window)(const char* title, int x, int y, int width, int height,
                           uint32_t flags);
    void (*destroy_window)(void* window);
    void* (*get_window_surface)(void* window);
    void* (*create_rgb_surface_from)(void* pixels, int width, int height, int depth, int pitch,
                                     uint32_t rmask, uint32_t gmask, uint32_t bmask,
                                     uint32_t amask);
    void (*free_surface)(void* surface);
    int (*blit)(void* src, const void* srcrect, void* dst, void* dstrect);
    int (*update_window_surface)(void* window);
    int (*poll_event)(void* event);
} SdlApi;

typedef struct SdlPresenter {
    SdlApi api;
    void* window;
    void* frame_surface;
} SdlPresenter;

typedef struct GfxBackend GfxBackend;

