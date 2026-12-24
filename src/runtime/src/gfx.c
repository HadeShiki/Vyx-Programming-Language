#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif
#include "gfx.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
} GfxApp;

static const double kPi = 3.14159265358979323846;

#if defined(_WIN32)
static const char kHlslSource[] =
    "\n"
    "cbuffer DrawConstants : register(b0) {\n"
    "    row_major float4x4 worldViewProj;\n"
    "    float4 materialColor;\n"
    "    float4 lightDir;\n"
    "    float4 lightColor;\n"
    "};\n"
    "\n"
    "struct VSInput {\n"
    "    float3 position : POSITION;\n"
    "    float3 normal : NORMAL;\n"
    "    float2 uv : TEXCOORD0;\n"
    "};\n"
    "\n"
    "struct PSInput {\n"
    "    float4 position : SV_POSITION;\n"
    "    float3 normal : NORMAL;\n"
    "    float2 uv : TEXCOORD0;\n"
    "};\n"
    "\n"
    "PSInput vs_main(VSInput input) {\n"
    "    PSInput output;\n"
    "    output.position = mul(float4(input.position, 1.0), worldViewProj);\n"
    "    output.normal = input.normal;\n"
    "    output.uv = input.uv;\n"
    "    return output;\n"
    "}\n"
    "\n"
    "float4 ps_main(PSInput input) : SV_TARGET {\n"
    "    float3 normal = normalize(input.normal);\n"
    "    float3 toLight = normalize(lightDir.xyz);\n"
    "    float diffuse = saturate(dot(normal, toLight));\n"
    "    float3 ambient = materialColor.rgb * 0.18;\n"
    "    float3 lit = ambient + materialColor.rgb * lightColor.rgb * diffuse;\n"
    "    return float4(lit, materialColor.a);\n"
    "}\n"
    "\n"
    "float4 ps_unlit(PSInput input) : SV_TARGET {\n"
    "    return float4(input.normal, 1.0);\n"
    "}\n"
    "\n"
    "float4 ps_flat(PSInput input) : SV_TARGET {\n"
    "    return float4(materialColor.rgb, materialColor.a);\n"
    "}\n"
    "\n"
    "struct VSInstInput {\n"
    "    float3 position : POSITION;\n"
    "    float3 normal : NORMAL;\n"
    "    float2 uv : TEXCOORD0;\n"
    "    float4 model0 : TEXCOORD1;\n"
    "    float4 model1 : TEXCOORD2;\n"
    "    float4 model2 : TEXCOORD3;\n"
    "    float4 model3 : TEXCOORD4;\n"
    "    float4 color : TEXCOORD5;\n"
    "};\n"
    "\n"
    "struct PSInstInput {\n"
    "    float4 position : SV_POSITION;\n"
    "    float3 normal : NORMAL;\n"
    "    float3 color : COLOR;\n"
    "};\n"
    "\n"
    "PSInstInput vs_inst(VSInstInput input) {\n"
    "    float4 p = float4(input.position, 1.0);\n"
    "    float4 world = p.x * input.model0 + p.y * input.model1 + p.z * input.model2 + p.w * input.model3;\n"
    "    PSInstInput output;\n"
    "    output.position = mul(world, worldViewProj);\n"
    "    output.normal = input.normal.x * input.model0.xyz + input.normal.y * input.model1.xyz + input.normal.z * input.model2.xyz;\n"
    "    output.color = input.color.rgb;\n"
    "    return output;\n"
    "}\n"
    "\n"
    "float4 ps_inst(PSInstInput input) : SV_TARGET {\n"
    "    float3 normal = normalize(input.normal);\n"
    "    float3 toLight = normalize(lightDir.xyz);\n"
    "    float diffuse = saturate(dot(normal, toLight));\n"
    "    float3 lit = input.color * 0.18 + input.color * lightColor.rgb * diffuse;\n"
    "    return float4(lit, 1.0);\n"
    "}\n";
#endif

static char* last_error_text = NULL;
static GfxApp** apps = NULL;
static size_t app_count = 1;
static size_t app_capacity = 0;
static MeshData* meshes = NULL;
static size_t mesh_count = 1;
static size_t mesh_capacity = 0;
static Material* materials = NULL;
static size_t material_count = 1;
static size_t material_capacity = 0;
static Camera* cameras = NULL;
static size_t camera_count = 1;
static size_t camera_capacity = 0;
static int shape_mesh_handles[VYX_GFX_SHAPE_COUNT] = {0};

static void set_error(const char* message) {
    const char* text = message ? message : "";
    size_t length = strlen(text);
    char* copy = (char*)realloc(last_error_text, length + 1);
    if (!copy) return;
    memcpy(copy, text, length + 1);
    last_error_text = copy;
}

static void clear_error(void) {
    if (!last_error_text) {
        last_error_text = (char*)calloc(1, 1);
        return;
    }
    last_error_text[0] = '\0';
}

static void set_error_text(const char* prefix, const char* detail) {
    size_t prefix_length = strlen(prefix);
    size_t detail_length = strlen(detail);
    char* text = (char*)malloc(prefix_length + detail_length + 1);
    if (!text) return;
    memcpy(text, prefix, prefix_length);
    memcpy(text + prefix_length, detail, detail_length + 1);
    set_error(text);
    free(text);
}

static int reserve_array(void*** array, size_t* capacity, size_t needed) {
    if (needed <= *capacity) return 1;
    size_t next = *capacity ? *capacity * 2 : 8;
    while (next < needed) next *= 2;
    void** grown = (void**)realloc(*array, next * sizeof(void*));
    if (!grown) return 0;
    *array = grown;
    *capacity = next;
    return 1;
}

static int push_app(GfxApp* app) {
    size_t index = app_count;
    if (!reserve_array((void***)&apps, &app_capacity, index + 1)) return 0;
    apps[index] = app;
    app_count = index + 1;
    return (int)index;
}

static int push_mesh(const MeshData* mesh) {
    size_t index = mesh_count;
    if (index >= mesh_capacity) {
        size_t next = mesh_capacity ? mesh_capacity * 2 : 8;
        MeshData* grown = (MeshData*)realloc(meshes, next * sizeof(MeshData));
        if (!grown) return 0;
        memset(grown + mesh_capacity, 0, (next - mesh_capacity) * sizeof(MeshData));
        meshes = grown;
        mesh_capacity = next;
    }
    meshes[index] = *mesh;
    mesh_count = index + 1;
    return (int)index;
}

static int push_material(const Material* material) {
    size_t index = material_count;
    if (index >= material_capacity) {
        size_t next = material_capacity ? material_capacity * 2 : 8;
        Material* grown = (Material*)realloc(materials, next * sizeof(Material));
        if (!grown) return 0;
        memset(grown + material_capacity, 0, (next - material_capacity) * sizeof(Material));
        materials = grown;
        material_capacity = next;
    }
    materials[index] = *material;
    material_count = index + 1;
    return (int)index;
}

static int push_camera(const Camera* camera) {
    size_t index = camera_count;
    if (index >= camera_capacity) {
        size_t next = camera_capacity ? camera_capacity * 2 : 8;
        Camera* grown = (Camera*)realloc(cameras, next * sizeof(Camera));
        if (!grown) return 0;
        memset(grown + camera_capacity, 0, (next - camera_capacity) * sizeof(Camera));
        cameras = grown;
        camera_capacity = next;
    }
    cameras[index] = *camera;
    camera_count = index + 1;
    return (int)index;
}

static GfxApp* find_app(int handle) {
    if (handle <= 0 || handle >= (int)app_count) return NULL;
    return apps[handle];
}

static double monotonic_seconds(void) {
#if defined(_WIN32)
    LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)frequency.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
#endif
}

static void update_mouse(GfxApp* app, double x, double y) {
    if (!app->mouse_initialized) {
        app->mouse_x = x;
        app->mouse_y = y;
        app->mouse_initialized = 1;
        return;
    }
    app->mouse_delta_x += x - app->mouse_x;
    app->mouse_delta_y += y - app->mouse_y;
    app->mouse_x = x;
    app->mouse_y = y;
}

static void init_app_state(GfxApp* app) {
    const double now = monotonic_seconds();
    app->start_time = now;
    app->last_frame_time = now;
    app->delta_time = 0.0;
    app->light_dir[0] = 0.5;
    app->light_dir[1] = 0.9;
    app->light_dir[2] = -0.6;
    app->light_color[0] = 1.0;
    app->light_color[1] = 0.96;
    app->light_color[2] = 0.9;
}

static int key_from_name(const char* key) {
    if (!key || !*key) return 0;
    char lower[32];
    size_t length = 0;
    while (key[length] && length + 1 < sizeof(lower)) {
        lower[length] = (char)tolower((unsigned char)key[length]);
        ++length;
    }
    lower[length] = '\0';
    if (length == 1) {
        if ((lower[0] >= 'a' && lower[0] <= 'z') || (lower[0] >= '0' && lower[0] <= '9')) {
            return (unsigned char)lower[0];
        }
        if (lower[0] == ' ') return kGfxKeySpace;
    }
    if (strcmp(lower, "left") == 0) return kGfxKeyLeft;
    if (strcmp(lower, "right") == 0) return kGfxKeyRight;
    if (strcmp(lower, "up") == 0) return kGfxKeyUp;
    if (strcmp(lower, "down") == 0) return kGfxKeyDown;
    if (strcmp(lower, "space") == 0) return kGfxKeySpace;
    if (strcmp(lower, "enter") == 0 || strcmp(lower, "return") == 0) return kGfxKeyEnter;
    if (strcmp(lower, "escape") == 0 || strcmp(lower, "esc") == 0) return kGfxKeyEscape;
    if (strcmp(lower, "shift") == 0) return kGfxKeyShift;
    if (strcmp(lower, "ctrl") == 0 || strcmp(lower, "control") == 0) return kGfxKeyCtrl;
    if (strcmp(lower, "alt") == 0) return kGfxKeyAlt;
    if (strcmp(lower, "tab") == 0) return kGfxKeyTab;
    if (strcmp(lower, "backspace") == 0 || strcmp(lower, "back") == 0) return kGfxKeyBackspace;
    if (strcmp(lower, "delete") == 0 || strcmp(lower, "del") == 0) return kGfxKeyDelete;
    if (strcmp(lower, "home") == 0) return kGfxKeyHome;
    if (strcmp(lower, "end") == 0) return kGfxKeyEnd;
    if (strcmp(lower, "pageup") == 0 || strcmp(lower, "page_up") == 0) return kGfxKeyPageUp;
    if (strcmp(lower, "pagedown") == 0 || strcmp(lower, "page_down") == 0) return kGfxKeyPageDown;
    if (strcmp(lower, "insert") == 0 || strcmp(lower, "ins") == 0) return kGfxKeyInsert;
    if (strcmp(lower, "mouse_left") == 0 || strcmp(lower, "mouseleft") == 0 ||
        strcmp(lower, "lmb") == 0) return kGfxKeyMouseLeft;
    if (strcmp(lower, "mouse_right") == 0 || strcmp(lower, "mouseright") == 0 ||
        strcmp(lower, "rmb") == 0) return kGfxKeyMouseRight;
    if (strcmp(lower, "mouse_middle") == 0 || strcmp(lower, "mousemiddle") == 0 ||
        strcmp(lower, "mmb") == 0) return kGfxKeyMouseMiddle;
    if (lower[0] == 'f') {
        int number = atoi(lower + 1);
        if (number >= 1 && number <= 12) return kGfxKeyF1 + number - 1;
    }
    return 0;
}

static int key_from_sdl(int32_t symbol) {
    if ((symbol >= 'a' && symbol <= 'z') || (symbol >= '0' && symbol <= '9')) return symbol;
    if (symbol >= 'A' && symbol <= 'Z') return tolower(symbol);
    switch (symbol) {
        case 8: return kGfxKeyBackspace;
        case 9: return kGfxKeyTab;
        case 13: return kGfxKeyEnter;
        case 27: return kGfxKeyEscape;
        case 32: return kGfxKeySpace;
        case 127: return kGfxKeyDelete;
        case 1073741882: return kGfxKeyF1;
        case 1073741883: return kGfxKeyF1 + 1;
        case 1073741884: return kGfxKeyF1 + 2;
        case 1073741885: return kGfxKeyF1 + 3;
        case 1073741886: return kGfxKeyF1 + 4;
        case 1073741887: return kGfxKeyF1 + 5;
        case 1073741888: return kGfxKeyF1 + 6;
        case 1073741889: return kGfxKeyF1 + 7;
        case 1073741890: return kGfxKeyF1 + 8;
        case 1073741891: return kGfxKeyF1 + 9;
        case 1073741892: return kGfxKeyF1 + 10;
        case 1073741893: return kGfxKeyF1 + 11;
        case 1073741897: return kGfxKeyInsert;
        case 1073741898: return kGfxKeyHome;
        case 1073741899: return kGfxKeyPageUp;
        case 1073741901: return kGfxKeyEnd;
        case 1073741902: return kGfxKeyPageDown;
        case 1073741903: return kGfxKeyRight;
        case 1073741904: return kGfxKeyLeft;
        case 1073741905: return kGfxKeyDown;
        case 1073741906: return kGfxKeyUp;
        case 1073742048:
        case 1073742052: return kGfxKeyCtrl;
        case 1073742049:
        case 1073742053: return kGfxKeyShift;
        case 1073742050:
        case 1073742054: return kGfxKeyAlt;
        default: return 0;
    }
}

static float color_channel(double value) {
    if (value < 0.0) value = 0.0;
    if (value > 1.0) value = 1.0;
    return (float)value;
}

static Mat4 multiply_mat4(const Mat4* a, const Mat4* b) {
    Mat4 result;
    memset(&result, 0, sizeof(result));
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a->m[row * 4 + k] * b->m[k * 4 + col];
            }
            result.m[row * 4 + col] = sum;
        }
    }
    return result;
}

static Mat4 scale_translation_matrix(double x, double y, double z, double sx, double sy,
                                     double sz) {
    Mat4 result;
    memset(&result, 0, sizeof(result));
    result.m[0] = (float)sx;
    result.m[5] = (float)sy;
    result.m[10] = (float)sz;
    result.m[12] = (float)x;
    result.m[13] = (float)y;
    result.m[14] = (float)z;
    result.m[15] = 1.0f;
    return result;
}

static Mat4 translation_matrix(double x, double y, double z) {
    return scale_translation_matrix(x, y, z, 1.0, 1.0, 1.0);
}

static Mat4 scale_matrix(double sx, double sy, double sz) {
    return scale_translation_matrix(0.0, 0.0, 0.0, sx, sy, sz);
}

static Mat4 rotation_x_matrix(double degrees) {
    const double radians = degrees * kPi / 180.0;
    const double cosine = cos(radians);
    const double sine = sin(radians);
    Mat4 result;
    memset(&result, 0, sizeof(result));
    result.m[0] = 1.0f;
    result.m[5] = (float)cosine;
    result.m[6] = (float)sine;
    result.m[9] = (float)-sine;
    result.m[10] = (float)cosine;
    result.m[15] = 1.0f;
    return result;
}

static Mat4 rotation_y_matrix(double degrees) {
    const double radians = degrees * kPi / 180.0;
    const double cosine = cos(radians);
    const double sine = sin(radians);
    Mat4 result;
    memset(&result, 0, sizeof(result));
    result.m[0] = (float)cosine;
    result.m[2] = (float)-sine;
    result.m[5] = 1.0f;
    result.m[8] = (float)sine;
    result.m[10] = (float)cosine;
    result.m[15] = 1.0f;
    return result;
}

static Mat4 rotation_z_matrix(double degrees) {
    const double radians = degrees * kPi / 180.0;
    const double cosine = cos(radians);
    const double sine = sin(radians);
    Mat4 result;
    memset(&result, 0, sizeof(result));
    result.m[0] = (float)cosine;
    result.m[1] = (float)sine;
    result.m[4] = (float)-sine;
    result.m[5] = (float)cosine;
    result.m[10] = 1.0f;
    result.m[15] = 1.0f;
    return result;
}

static Mat4 shape_matrix(const VyxGfxShape* shape) {
    const Mat4 scale = scale_matrix(shape->sx, shape->sy, shape->sz);
    const Mat4 rx = rotation_x_matrix(shape->rx);
    const Mat4 ry = rotation_y_matrix(shape->ry);
    const Mat4 rz = rotation_z_matrix(shape->rz);
    const Mat4 translate = translation_matrix(shape->x, shape->y, shape->z);
    Mat4 result = multiply_mat4(&scale, &rx);
    result = multiply_mat4(&result, &ry);
    result = multiply_mat4(&result, &rz);
    result = multiply_mat4(&result, &translate);
    return result;
}

static Vec3 normalize_vec3(Vec3 value) {
    const double length = sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
    if (length < 1e-12) {
        Vec3 fallback = {0.0, 0.0, 1.0};
        return fallback;
    }
    Vec3 result = {value.x / length, value.y / length, value.z / length};
    return result;
}

static Vec3 cross_vec3(Vec3 a, Vec3 b) {
    Vec3 result = {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    return result;
}

static double dot_vec3(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static Mat4 look_at_matrix(const Camera* camera) {
    Vec3 eye = {camera->eye[0], camera->eye[1], camera->eye[2]};
    Vec3 target = {camera->target[0], camera->target[1], camera->target[2]};
    Vec3 forward = {target.x - eye.x, target.y - eye.y, target.z - eye.z};
    Vec3 z_axis = normalize_vec3(forward);
    Vec3 up = {0.0, 1.0, 0.0};
    Vec3 x_axis = normalize_vec3(cross_vec3(z_axis, up));
    Vec3 y_axis = cross_vec3(x_axis, z_axis);
    Mat4 result;
    memset(&result, 0, sizeof(result));
    result.m[0] = (float)x_axis.x;
    result.m[1] = (float)y_axis.x;
    result.m[2] = (float)z_axis.x;
    result.m[4] = (float)x_axis.y;
    result.m[5] = (float)y_axis.y;
    result.m[6] = (float)z_axis.y;
    result.m[8] = (float)x_axis.z;
    result.m[9] = (float)y_axis.z;
    result.m[10] = (float)z_axis.z;
    result.m[12] = (float)(-dot_vec3(x_axis, eye));
    result.m[13] = (float)(-dot_vec3(y_axis, eye));
    result.m[14] = (float)(-dot_vec3(z_axis, eye));
    result.m[15] = 1.0f;
    return result;
}

static Mat4 perspective_matrix(double fov_degrees, double aspect, double near_plane,
                               double far_plane) {
    const double scale = 1.0 / tan(fov_degrees * 0.5 * kPi / 180.0);
    Mat4 result;
    memset(&result, 0, sizeof(result));
    result.m[0] = (float)(scale / aspect);
    result.m[5] = (float)scale;
    result.m[10] = (float)(far_plane / (far_plane - near_plane));
    result.m[11] = 1.0f;
    result.m[14] = (float)(-near_plane * far_plane / (far_plane - near_plane));
    return result;
}

static void append_vertex(float* data, size_t* count, float x, float y, float z, float nx,
                          float ny, float nz, float u, float v) {
    float* vertex = data + *count * 8;
    vertex[0] = x;
    vertex[1] = y;
    vertex[2] = z;
    vertex[3] = nx;
    vertex[4] = ny;
    vertex[5] = nz;
    vertex[6] = u;
    vertex[7] = v;
    ++*count;
}

static void fill_cube_vertices(float* data, float half, size_t* count) {
    *count = 0;
    append_vertex(data, count, -half, -half, -half, 0.0f, 0.0f, -1.0f, 0.0f, 1.0f);
    append_vertex(data, count, -half, half, -half, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f);
    append_vertex(data, count, half, half, -half, 0.0f, 0.0f, -1.0f, 1.0f, 0.0f);
    append_vertex(data, count, half, -half, -half, 0.0f, 0.0f, -1.0f, 1.0f, 1.0f);

    append_vertex(data, count, half, -half, half, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f);
    append_vertex(data, count, half, half, half, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    append_vertex(data, count, -half, half, half, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f);
    append_vertex(data, count, -half, -half, half, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);

    append_vertex(data, count, -half, -half, half, -1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
    append_vertex(data, count, -half, half, half, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    append_vertex(data, count, -half, half, -half, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f);
    append_vertex(data, count, -half, -half, -half, -1.0f, 0.0f, 0.0f, 1.0f, 1.0f);

    append_vertex(data, count, half, -half, -half, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
    append_vertex(data, count, half, half, -half, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    append_vertex(data, count, half, half, half, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f);
    append_vertex(data, count, half, -half, half, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f);

    append_vertex(data, count, -half, half, -half, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f);
    append_vertex(data, count, -half, half, half, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    append_vertex(data, count, half, half, half, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f);
    append_vertex(data, count, half, half, -half, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f);

    append_vertex(data, count, -half, -half, half, 0.0f, -1.0f, 0.0f, 0.0f, 1.0f);
    append_vertex(data, count, -half, -half, -half, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f);
    append_vertex(data, count, half, -half, -half, 0.0f, -1.0f, 0.0f, 1.0f, 0.0f);
    append_vertex(data, count, half, -half, half, 0.0f, -1.0f, 0.0f, 1.0f, 1.0f);
}

static void fill_cube_indices(uint32_t* data) {
    size_t cursor = 0;
    for (uint32_t face = 0; face < 6; ++face) {
        const uint32_t base = face * 4;
        data[cursor++] = base;
        data[cursor++] = base + 1;
        data[cursor++] = base + 2;
        data[cursor++] = base;
        data[cursor++] = base + 2;
        data[cursor++] = base + 3;
    }
}

typedef struct MeshBuilder {
    float* vertices;
    uint32_t* indices;
    size_t vertex_count;
    size_t index_count;
    size_t vertex_capacity;
    size_t index_capacity;
    int failed;
} MeshBuilder;

static uint32_t mesh_vertex(MeshBuilder* builder, double x, double y, double z, double nx,
                            double ny, double nz, double u, double v) {
    if (builder->failed) return 0;
    if (builder->vertex_count == builder->vertex_capacity) {
        size_t next = builder->vertex_capacity ? builder->vertex_capacity * 2 : 64;
        float* grown = (float*)realloc(builder->vertices, next * 8 * sizeof(float));
        if (!grown) {
            builder->failed = 1;
            return 0;
        }
        builder->vertices = grown;
        builder->vertex_capacity = next;
    }
    float* vertex = builder->vertices + builder->vertex_count * 8;
    vertex[0] = (float)x;
    vertex[1] = (float)y;
    vertex[2] = (float)z;
    vertex[3] = (float)nx;
    vertex[4] = (float)ny;
    vertex[5] = (float)nz;
    vertex[6] = (float)u;
    vertex[7] = (float)v;
    return (uint32_t)builder->vertex_count++;
}

static void mesh_triangle(MeshBuilder* builder, uint32_t a, uint32_t b, uint32_t c) {
    if (builder->failed) return;
    if (builder->index_count + 3 > builder->index_capacity) {
        size_t next = builder->index_capacity ? builder->index_capacity * 2 : 128;
        uint32_t* grown = (uint32_t*)realloc(builder->indices, next * sizeof(uint32_t));
        if (!grown) {
            builder->failed = 1;
            return;
        }
        builder->indices = grown;
        builder->index_capacity = next;
    }
    builder->indices[builder->index_count++] = a;
    builder->indices[builder->index_count++] = b;
    builder->indices[builder->index_count++] = c;
}

static int mesh_builder_finish(MeshBuilder* builder) {
    int handle = 0;
    if (!builder->failed && builder->vertex_count > 0 && builder->index_count >= 3) {
        handle = vyx_gfx_create_mesh(builder->vertices, (int)builder->vertex_count,
                                     builder->indices, (int)builder->index_count);
    }
    free(builder->vertices);
    free(builder->indices);
    memset(builder, 0, sizeof(*builder));
    return handle;
}

static int make_plane_mesh(void) {
    MeshBuilder builder;
    memset(&builder, 0, sizeof(builder));
    mesh_vertex(&builder, -0.5, -0.5, 0.0, 0.0, 0.0, -1.0, 0.0, 1.0);
    mesh_vertex(&builder, 0.5, -0.5, 0.0, 0.0, 0.0, -1.0, 1.0, 1.0);
    mesh_vertex(&builder, 0.5, 0.5, 0.0, 0.0, 0.0, -1.0, 1.0, 0.0);
    mesh_vertex(&builder, -0.5, 0.5, 0.0, 0.0, 0.0, -1.0, 0.0, 0.0);
    mesh_triangle(&builder, 0, 1, 2);
    mesh_triangle(&builder, 0, 2, 3);
    return mesh_builder_finish(&builder);
}

static int make_cube_mesh(void) {
    float vertices[24 * 8];
    uint32_t indices[36];
    size_t vertex_rows = 0;
    fill_cube_vertices(vertices, 0.5f, &vertex_rows);
    fill_cube_indices(indices);
    return vyx_gfx_create_mesh(vertices, (int)vertex_rows, indices, 36);
}

static int make_sphere_mesh(void) {
    const int slices = 24;
    const int stacks = 16;
    const double radius = 0.5;
    MeshBuilder builder;
    memset(&builder, 0, sizeof(builder));
    for (int stack = 0; stack <= stacks; ++stack) {
        const double phi = kPi * (double)stack / (double)stacks;
        const double ring_radius = sin(phi) * radius;
        const double y = cos(phi) * radius;
        for (int slice = 0; slice <= slices; ++slice) {
            const double theta = 2.0 * kPi * (double)slice / (double)slices;
            const double x = cos(theta) * ring_radius;
            const double z = sin(theta) * ring_radius;
            mesh_vertex(&builder, x, y, z, x / radius, y / radius, z / radius,
                        (double)slice / (double)slices, (double)stack / (double)stacks);
        }
    }
    for (int stack = 0; stack < stacks; ++stack) {
        for (int slice = 0; slice < slices; ++slice) {
            const uint32_t a = (uint32_t)(stack * (slices + 1) + slice);
            const uint32_t b = a + (uint32_t)(slices + 1);
            mesh_triangle(&builder, a, b, a + 1);
            mesh_triangle(&builder, a + 1, b, b + 1);
        }
    }
    return mesh_builder_finish(&builder);
}

static int make_cylinder_mesh(void) {
    const int segments = 24;
    const double radius = 0.5;
    const double half_height = 0.5;
    MeshBuilder builder;
    memset(&builder, 0, sizeof(builder));
    for (int i = 0; i <= segments; ++i) {
        const double theta = 2.0 * kPi * (double)i / (double)segments;
        const double x = cos(theta) * radius;
        const double z = sin(theta) * radius;
        const double nx = cos(theta);
        const double nz = sin(theta);
        mesh_vertex(&builder, x, half_height, z, nx, 0.0, nz, (double)i / (double)segments, 0.0);
        mesh_vertex(&builder, x, -half_height, z, nx, 0.0, nz, (double)i / (double)segments, 1.0);
    }
    for (int i = 0; i < segments; ++i) {
        const uint32_t top0 = (uint32_t)(i * 2);
        const uint32_t bottom0 = top0 + 1;
        const uint32_t top1 = top0 + 2;
        const uint32_t bottom1 = top0 + 3;
        mesh_triangle(&builder, top0, bottom0, top1);
        mesh_triangle(&builder, top1, bottom0, bottom1);
    }
    const uint32_t top_center = mesh_vertex(&builder, 0.0, half_height, 0.0, 0.0, 1.0, 0.0, 0.5, 0.5);
    const uint32_t bottom_center = mesh_vertex(&builder, 0.0, -half_height, 0.0, 0.0, -1.0, 0.0, 0.5, 0.5);
    uint32_t top_ring = mesh_vertex(&builder, radius, half_height, 0.0, 0.0, 1.0, 0.0, 1.0, 0.5);
    uint32_t bottom_ring = mesh_vertex(&builder, radius, -half_height, 0.0, 0.0, -1.0, 0.0, 1.0, 0.5);
    for (int i = 1; i <= segments; ++i) {
        const double theta = 2.0 * kPi * (double)i / (double)segments;
        const double x = cos(theta) * radius;
        const double z = sin(theta) * radius;
        const uint32_t next_top = mesh_vertex(&builder, x, half_height, z, 0.0, 1.0, 0.0,
                                              (double)i / (double)segments, 0.5);
        const uint32_t next_bottom = mesh_vertex(&builder, x, -half_height, z, 0.0, -1.0, 0.0,
                                                 (double)i / (double)segments, 0.5);
        mesh_triangle(&builder, top_center, next_top, top_ring);
        mesh_triangle(&builder, bottom_center, bottom_ring, next_bottom);
        top_ring = next_top;
        bottom_ring = next_bottom;
    }
    return mesh_builder_finish(&builder);
}

static int make_cone_mesh(void) {
    const int segments = 24;
    const double radius = 0.5;
    const double half_height = 0.5;
    MeshBuilder builder;
    memset(&builder, 0, sizeof(builder));
    for (int i = 0; i < segments; ++i) {
        const double a0 = 2.0 * kPi * (double)i / (double)segments;
        const double a1 = 2.0 * kPi * (double)(i + 1) / (double)segments;
        const double mid = (a0 + a1) * 0.5;
        const double side_length = sqrt(radius * radius + (2.0 * half_height) * (2.0 * half_height));
        const double apex_normal_y = radius / side_length;
        const double ring_normal_y = (2.0 * half_height) / side_length;
        const uint32_t apex = mesh_vertex(&builder, 0.0, half_height, 0.0, cos(mid) * ring_normal_y,
                                          apex_normal_y, sin(mid) * ring_normal_y, 0.5, 0.0);
        const uint32_t left = mesh_vertex(&builder, cos(a0) * radius, -half_height,
                                          sin(a0) * radius, cos(a0) * ring_normal_y, apex_normal_y,
                                          sin(a0) * ring_normal_y, (double)i / (double)segments, 1.0);
        const uint32_t right = mesh_vertex(&builder, cos(a1) * radius, -half_height,
                                           sin(a1) * radius, cos(a1) * ring_normal_y, apex_normal_y,
                                           sin(a1) * ring_normal_y,
                                           (double)(i + 1) / (double)segments, 1.0);
        mesh_triangle(&builder, apex, left, right);
    }
    const uint32_t base_center = mesh_vertex(&builder, 0.0, -half_height, 0.0, 0.0, -1.0, 0.0, 0.5, 0.5);
    uint32_t base_ring = mesh_vertex(&builder, radius, -half_height, 0.0, 0.0, -1.0, 0.0, 1.0, 0.5);
    for (int i = 1; i <= segments; ++i) {
        const double theta = 2.0 * kPi * (double)i / (double)segments;
        const uint32_t next_ring = mesh_vertex(&builder, cos(theta) * radius, -half_height,
                                               sin(theta) * radius, 0.0, -1.0, 0.0,
                                               (double)i / (double)segments, 0.5);
        mesh_triangle(&builder, base_center, base_ring, next_ring);
        base_ring = next_ring;
    }
    return mesh_builder_finish(&builder);
}

static int make_torus_mesh(void) {
    const int major_segments = 24;
    const int minor_segments = 12;
    const double major_radius = 0.35;
    const double minor_radius = 0.15;
    MeshBuilder builder;
    memset(&builder, 0, sizeof(builder));
    for (int major = 0; major <= major_segments; ++major) {
        const double u = 2.0 * kPi * (double)major / (double)major_segments;
        for (int minor = 0; minor <= minor_segments; ++minor) {
            const double v = 2.0 * kPi * (double)minor / (double)minor_segments;
            const double ring = major_radius + minor_radius * cos(v);
            const double x = ring * cos(u);
            const double y = minor_radius * sin(v);
            const double z = ring * sin(u);
            const double nx = cos(v) * cos(u);
            const double ny = sin(v);
            const double nz = cos(v) * sin(u);
            mesh_vertex(&builder, x, y, z, nx, ny, nz, (double)major / (double)major_segments,
                        (double)minor / (double)minor_segments);
        }
    }
    for (int major = 0; major < major_segments; ++major) {
        for (int minor = 0; minor < minor_segments; ++minor) {
            const uint32_t a = (uint32_t)(major * (minor_segments + 1) + minor);
            const uint32_t b = a + (uint32_t)(minor_segments + 1);
            mesh_triangle(&builder, a, b, a + 1);
            mesh_triangle(&builder, a + 1, b, b + 1);
        }
    }
    return mesh_builder_finish(&builder);
}

static int builtin_mesh_handle(int kind) {
    if (kind < 0 || kind >= VYX_GFX_SHAPE_COUNT) return 0;
    if (shape_mesh_handles[kind] != 0) return shape_mesh_handles[kind];
    int handle = 0;
    switch (kind) {
        case VYX_GFX_PLANE: handle = make_plane_mesh(); break;
        case VYX_GFX_CUBE: handle = make_cube_mesh(); break;
        case VYX_GFX_SPHERE: handle = make_sphere_mesh(); break;
        case VYX_GFX_CYLINDER: handle = make_cylinder_mesh(); break;
        case VYX_GFX_CONE: handle = make_cone_mesh(); break;
        case VYX_GFX_TORUS: handle = make_torus_mesh(); break;
        default: break;
    }
    if (handle == 0) return 0;
    shape_mesh_handles[kind] = handle;
    return handle;
}

static uint32_t pack_rgba(float red, float green, float blue, float alpha) {
    const uint32_t r = (uint32_t)(red * 255.0f + 0.5f) & 255u;
    const uint32_t g = (uint32_t)(green * 255.0f + 0.5f) & 255u;
    const uint32_t b = (uint32_t)(blue * 255.0f + 0.5f) & 255u;
    const uint32_t a = (uint32_t)(alpha * 255.0f + 0.5f) & 255u;
    return r | (g << 8) | (b << 16) | (a << 24);
}

static uint32_t* pixel_buffer(GfxApp* app) {
    return (uint32_t*)app->pixels;
}

static void soft_fill_rect(GfxApp* app, double x, double y, double width, double height,
                           float red, float green, float blue) {
    if (!app->pixels) return;
    int x0 = (int)floor(x);
    int y0 = (int)floor(y);
    int x1 = (int)ceil(x + width);
    int y1 = (int)ceil(y + height);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > app->width) x1 = app->width;
    if (y1 > app->height) y1 = app->height;
    if (x0 >= x1 || y0 >= y1) return;
    const uint32_t color = pack_rgba(red, green, blue, 1.0f);
    uint32_t* pixels = pixel_buffer(app);
    const int span = x1 - x0;
    for (int py = y0; py < y1; ++py) {
        uint32_t* row = pixels + (size_t)py * (size_t)app->width + x0;
        for (int i = 0; i < span; ++i) row[i] = color;
    }
}

static double edge_function(double ax, double ay, double bx, double by, double px, double py) {
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

static void soft_fill_triangle(GfxApp* app, const double points[3][2], float red, float green,
                               float blue) {
    if (!app->pixels) return;
    const double area = edge_function(points[0][0], points[0][1], points[1][0], points[1][1],
                                      points[2][0], points[2][1]);
    if (fabs(area) < 1e-9) return;
    double min_x = points[0][0];
    double max_x = points[0][0];
    double min_y = points[0][1];
    double max_y = points[0][1];
    for (int i = 1; i < 3; ++i) {
        if (points[i][0] < min_x) min_x = points[i][0];
        if (points[i][0] > max_x) max_x = points[i][0];
        if (points[i][1] < min_y) min_y = points[i][1];
        if (points[i][1] > max_y) max_y = points[i][1];
    }
    int x0 = (int)floor(min_x);
    int y0 = (int)floor(min_y);
    int x1 = (int)ceil(max_x);
    int y1 = (int)ceil(max_y);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > app->width) x1 = app->width;
    if (y1 > app->height) y1 = app->height;
    if (x0 >= x1 || y0 >= y1) return;
    const uint32_t color = pack_rgba(red, green, blue, 1.0f);
    uint32_t* pixels = pixel_buffer(app);
    for (int py = y0; py < y1; ++py) {
        const double cy = (double)py + 0.5;
        for (int px = x0; px < x1; ++px) {
            const double cx = (double)px + 0.5;
            const double w0 = edge_function(points[1][0], points[1][1], points[2][0],
                                            points[2][1], cx, cy) / area;
            const double w1 = edge_function(points[2][0], points[2][1], points[0][0],
                                            points[0][1], cx, cy) / area;
            const double w2 = edge_function(points[0][0], points[0][1], points[1][0],
                                            points[1][1], cx, cy) / area;
            if (w0 < 0.0 || w1 < 0.0 || w2 < 0.0) continue;
            pixels[(size_t)py * (size_t)app->width + (size_t)px] = color;
        }
    }
}

static void soft_line(GfxApp* app, double x1, double y1, double x2, double y2, float red,
                      float green, float blue) {
    const double dx = x2 - x1;
    const double dy = y2 - y1;
    const double length = sqrt(dx * dx + dy * dy);
    if (length < 1e-9) return;
    const double half = 0.75;
    const double ox = -dy / length * half;
    const double oy = dx / length * half;
    const double first[3][2] = {
        {x1 + ox, y1 + oy}, {x2 + ox, y2 + oy}, {x2 - ox, y2 - oy},
    };
    const double second[3][2] = {
        {x1 + ox, y1 + oy}, {x2 - ox, y2 - oy}, {x1 - ox, y1 - oy},
    };
    soft_fill_triangle(app, first, red, green, blue);
    soft_fill_triangle(app, second, red, green, blue);
}

static void soft_clear(GfxApp* app, double red, double green, double blue, double alpha) {
    if (!app->pixels) return;
    const uint32_t color =
        pack_rgba(color_channel(red), color_channel(green), color_channel(blue),
                  color_channel(alpha));
    const size_t count = (size_t)app->width * (size_t)app->height;
    uint32_t* pixels = pixel_buffer(app);
    for (size_t i = 0; i < count; ++i) pixels[i] = color;
}

static void soft_begin_frame(GfxApp* app) {
    if (!app->depth) return;
    const size_t count = (size_t)app->width * (size_t)app->height;
    for (size_t i = 0; i < count; ++i) app->depth[i] = 1.0f;
}

static void transform_point(const Mat4* matrix, float x, float y, float z, float* ox,
                            float* oy, float* oz, float* ow) {
    *ox = x * matrix->m[0] + y * matrix->m[4] + z * matrix->m[8] + matrix->m[12];
    *oy = x * matrix->m[1] + y * matrix->m[5] + z * matrix->m[9] + matrix->m[13];
    *oz = x * matrix->m[2] + y * matrix->m[6] + z * matrix->m[10] + matrix->m[14];
    *ow = x * matrix->m[3] + y * matrix->m[7] + z * matrix->m[11] + matrix->m[15];
}

static int clip_polygon(const ClipVertex* input, int count, ClipVertex* output, int plane) {
    int out_count = 0;
    for (int i = 0; i < count; ++i) {
        const ClipVertex a = input[i];
        const ClipVertex b = input[(i + 1) % count];
        const float da = plane == 0 ? a.z : a.w - 1e-4f;
        const float db = plane == 0 ? b.z : b.w - 1e-4f;
        const int a_inside = da >= 0.0f;
        const int b_inside = db >= 0.0f;
        if (a_inside) output[out_count++] = a;
        if (a_inside != b_inside) {
            const float t = da / (da - db);
            ClipVertex v;
            v.x = a.x + (b.x - a.x) * t;
            v.y = a.y + (b.y - a.y) * t;
            v.z = a.z + (b.z - a.z) * t;
            v.w = a.w + (b.w - a.w) * t;
            v.r = a.r + (b.r - a.r) * t;
            v.g = a.g + (b.g - a.g) * t;
            v.b = a.b + (b.b - a.b) * t;
            output[out_count++] = v;
        }
    }
    return out_count;
}

static void soft_raster_screen_triangle(GfxApp* app, const ScreenVertex* v0,
                                        const ScreenVertex* v1, const ScreenVertex* v2) {
    if (!app->pixels || !app->depth) return;
    const double area = edge_function(v0->x, v0->y, v1->x, v1->y, v2->x, v2->y);
    if (fabs(area) < 1e-9) return;
    double min_x = v0->x;
    double max_x = v0->x;
    double min_y = v0->y;
    double max_y = v0->y;
    const ScreenVertex* vertices[3] = {v0, v1, v2};
    for (int i = 1; i < 3; ++i) {
        if (vertices[i]->x < min_x) min_x = vertices[i]->x;
        if (vertices[i]->x > max_x) max_x = vertices[i]->x;
        if (vertices[i]->y < min_y) min_y = vertices[i]->y;
        if (vertices[i]->y > max_y) max_y = vertices[i]->y;
    }
    int x0 = (int)floor(min_x);
    int y0 = (int)floor(min_y);
    int x1 = (int)ceil(max_x);
    int y1 = (int)ceil(max_y);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > app->width) x1 = app->width;
    if (y1 > app->height) y1 = app->height;
    if (x0 >= x1 || y0 >= y1) return;
    uint32_t* pixels = pixel_buffer(app);
    for (int py = y0; py < y1; ++py) {
        const double cy = (double)py + 0.5;
        for (int px = x0; px < x1; ++px) {
            const double cx = (double)px + 0.5;
            const double w0 = edge_function(v1->x, v1->y, v2->x, v2->y, cx, cy) / area;
            const double w1 = edge_function(v2->x, v2->y, v0->x, v0->y, cx, cy) / area;
            const double w2 = edge_function(v0->x, v0->y, v1->x, v1->y, cx, cy) / area;
            if (w0 < 0.0 || w1 < 0.0 || w2 < 0.0) continue;
            const double depth = w0 * v0->z + w1 * v1->z + w2 * v2->z;
            const size_t index = (size_t)py * (size_t)app->width + (size_t)px;
            if (depth < 0.0 || depth >= app->depth[index]) continue;
            app->depth[index] = (float)depth;
            const float red = (float)(w0 * v0->r + w1 * v1->r + w2 * v2->r);
            const float green = (float)(w0 * v0->g + w1 * v1->g + w2 * v2->g);
            const float blue = (float)(w0 * v0->b + w1 * v1->b + w2 * v2->b);
            pixels[index] = pack_rgba(red, green, blue, 1.0f);
        }
    }
}

static int viewport_vertex(GfxApp* app, const ClipVertex* input, ScreenVertex* output) {
    if (input->w <= 1e-6f) return 0;
    const double inv_w = 1.0 / (double)input->w;
    const double ndc_x = input->x * inv_w;
    const double ndc_y = input->y * inv_w;
    const double ndc_z = input->z * inv_w;
    output->x = (float)((ndc_x + 1.0) * 0.5 * (double)app->width);
    output->y = (float)((1.0 - ndc_y) * 0.5 * (double)app->height);
    output->z = (float)ndc_z;
    output->r = input->r;
    output->g = input->g;
    output->b = input->b;
    return 1;
}

static void soft_draw_mesh(GfxApp* app, const Camera* camera, const MeshData* mesh,
                           const float* color, const Mat4* world, int unlit) {
    if (!app->pixels || !app->depth || !mesh || !mesh->vertices || !mesh->indices) return;
    const Mat4 view = look_at_matrix(camera);
    const double aspect = (double)app->width / (double)app->height;
    const Mat4 projection = perspective_matrix(camera->fov_degrees, aspect, camera->near_plane,
                                               camera->far_plane);
    const Mat4 world_view = multiply_mat4(world, &view);
    const Mat4 world_view_projection = multiply_mat4(&world_view, &projection);
    const Vec3 light = normalize_vec3(
        (Vec3){app->light_dir[0], app->light_dir[1], app->light_dir[2]});
    const float light_color[3] = {(float)app->light_color[0], (float)app->light_color[1],
                                  (float)app->light_color[2]};

    for (size_t i = 0; i + 2 < mesh->index_count; i += 3) {
        ClipVertex polygon[3];
        for (int k = 0; k < 3; ++k) {
            const uint32_t index = mesh->indices[i + (size_t)k];
            if ((size_t)index >= mesh->vertex_count) return;
            const Vertex* source = &mesh->vertices[index];
            ClipVertex v;
            transform_point(&world_view_projection, source->values[0], source->values[1],
                            source->values[2], &v.x, &v.y, &v.z, &v.w);
            const Vec3 raw_normal = {source->values[3], source->values[4], source->values[5]};
            const Vec3 rotated_normal = {
                raw_normal.x * world->m[0] + raw_normal.y * world->m[4] + raw_normal.z * world->m[8],
                raw_normal.x * world->m[1] + raw_normal.y * world->m[5] + raw_normal.z * world->m[9],
                raw_normal.x * world->m[2] + raw_normal.y * world->m[6] + raw_normal.z * world->m[10],
            };
            const Vec3 normal = normalize_vec3(rotated_normal);
            double diffuse = dot_vec3(normal, light);
            if (diffuse < 0.0) diffuse = 0.0;
            if (diffuse > 1.0) diffuse = 1.0;
            if (unlit) {
                v.r = color[0];
                v.g = color[1];
                v.b = color[2];
            } else {
                v.r = (float)(color[0] * 0.18 + color[0] * light_color[0] * diffuse);
                v.g = (float)(color[1] * 0.18 + color[1] * light_color[1] * diffuse);
                v.b = (float)(color[2] * 0.18 + color[2] * light_color[2] * diffuse);
            }
            polygon[k] = v;
        }
        ClipVertex w_clipped[8];
        ClipVertex z_clipped[8];
        int count = clip_polygon(polygon, 3, w_clipped, 1);
        if (count < 3) continue;
        count = clip_polygon(w_clipped, count, z_clipped, 0);
        if (count < 3) continue;
        ScreenVertex screen[8];
        int screen_count = 0;
        for (int k = 0; k < count; ++k) {
            ScreenVertex mapped;
            if (viewport_vertex(app, &z_clipped[k], &mapped)) screen[screen_count++] = mapped;
        }
        for (int k = 1; k + 1 < screen_count; ++k) {
            soft_raster_screen_triangle(app, &screen[0], &screen[k], &screen[k + 1]);
        }
    }
}

static int soft_save_bmp(GfxApp* app, const char* path) {
    if (!app->pixels || !path) return 0;
    FILE* file = fopen(path, "wb");
    if (!file) return 0;
    const int width = app->width;
    const int height = app->height;
    const uint32_t row_bytes = (uint32_t)((width * 3 + 3) & ~3);
    const uint32_t image_bytes = row_bytes * (uint32_t)height;
    unsigned char header[54];
    memset(header, 0, sizeof(header));
    header[0] = 'B';
    header[1] = 'M';
    const uint32_t file_size = 54u + image_bytes;
    memcpy(header + 2, &file_size, 4);
    const uint32_t offset = 54u;
    memcpy(header + 10, &offset, 4);
    const uint32_t info_size = 40u;
    memcpy(header + 14, &info_size, 4);
    memcpy(header + 18, &width, 4);
    memcpy(header + 22, &height, 4);
    const uint16_t planes = 1;
    memcpy(header + 26, &planes, 2);
    const uint16_t bits = 24;
    memcpy(header + 28, &bits, 2);
    memcpy(header + 34, &image_bytes, 4);
    int ok = fwrite(header, 1, sizeof(header), file) == sizeof(header);
    unsigned char* row = (unsigned char*)calloc(row_bytes, 1);
    if (!row) {
        fclose(file);
        return 0;
    }
    const uint8_t* pixels = app->pixels;
    for (int py = height - 1; py >= 0 && ok; --py) {
        const uint8_t* source = pixels + (size_t)py * (size_t)width * 4u;
        for (int px = 0; px < width; ++px) {
            row[px * 3 + 0] = source[px * 4 + 2];
            row[px * 3 + 1] = source[px * 4 + 1];
            row[px * 3 + 2] = source[px * 4 + 0];
        }
        ok = fwrite(row, 1, row_bytes, file) == row_bytes;
    }
    free(row);
    if (fclose(file) != 0) ok = 0;
    return ok;
}

#if defined(_WIN32)
static void set_error_hr(const char* prefix, HRESULT hr) {
    char code[32];
    snprintf(code, sizeof(code), "0x%08lX", (unsigned long)hr);
    set_error_text(prefix, code);
}

static int key_from_vk(WPARAM vk) {
    if (vk >= 'A' && vk <= 'Z') return tolower((int)vk);
    if (vk >= '0' && vk <= '9') return (int)vk;
    if (vk >= VK_F1 && vk <= VK_F12) return kGfxKeyF1 + (int)(vk - VK_F1);
    switch (vk) {
        case VK_LEFT: return kGfxKeyLeft;
        case VK_RIGHT: return kGfxKeyRight;
        case VK_UP: return kGfxKeyUp;
        case VK_DOWN: return kGfxKeyDown;
        case VK_SPACE: return kGfxKeySpace;
        case VK_RETURN: return kGfxKeyEnter;
        case VK_ESCAPE: return kGfxKeyEscape;
        case VK_SHIFT:
        case VK_LSHIFT:
        case VK_RSHIFT: return kGfxKeyShift;
        case VK_CONTROL:
        case VK_LCONTROL:
        case VK_RCONTROL: return kGfxKeyCtrl;
        case VK_MENU:
        case VK_LMENU:
        case VK_RMENU: return kGfxKeyAlt;
        case VK_TAB: return kGfxKeyTab;
        case VK_BACK: return kGfxKeyBackspace;
        case VK_DELETE: return kGfxKeyDelete;
        case VK_HOME: return kGfxKeyHome;
        case VK_END: return kGfxKeyEnd;
        case VK_PRIOR: return kGfxKeyPageUp;
        case VK_NEXT: return kGfxKeyPageDown;
        case VK_INSERT: return kGfxKeyInsert;
        default: return 0;
    }
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    GfxApp* app = NULL;
    if (message == WM_NCCREATE) {
        CREATESTRUCTW* create = (CREATESTRUCTW*)lParam;
        app = (GfxApp*)create->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)app);
    } else {
        app = (GfxApp*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    }
    if (message == WM_CLOSE) {
        if (app) app->open = 0;
        return 0;
    }
    if (message == WM_DESTROY) return 0;
    if (app) {
        switch (message) {
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN: {
                int code = key_from_vk(wParam);
                if (code) app->key_down[code] = 1;
                break;
            }
            case WM_KEYUP:
            case WM_SYSKEYUP: {
                int code = key_from_vk(wParam);
                if (code) app->key_down[code] = 0;
                break;
            }
            case WM_KILLFOCUS:
                memset(app->key_down, 0, sizeof(app->key_down));
                app->mouse_initialized = 0;
                break;
            case WM_MOUSEMOVE:
                update_mouse(app, (double)(short)LOWORD(lParam), (double)(short)HIWORD(lParam));
                break;
            case WM_LBUTTONDOWN: app->key_down[kGfxKeyMouseLeft] = 1; break;
            case WM_LBUTTONUP: app->key_down[kGfxKeyMouseLeft] = 0; break;
            case WM_RBUTTONDOWN: app->key_down[kGfxKeyMouseRight] = 1; break;
            case WM_RBUTTONUP: app->key_down[kGfxKeyMouseRight] = 0; break;
            case WM_MBUTTONDOWN: app->key_down[kGfxKeyMouseMiddle] = 1; break;
            case WM_MBUTTONUP: app->key_down[kGfxKeyMouseMiddle] = 0; break;
            default: break;
        }
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

static void pump_d3d_messages(GfxApp* app) {
    if (!app) return;
    MSG message;
    while (PeekMessageW(&message, app->hwnd, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

static int ensure_window_class(HINSTANCE instance) {
    static const wchar_t kClassName[] = L"VyxGfxD3D11Window";
    static HINSTANCE registered = NULL;
    if (registered == instance) return 1;
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return 0;
    registered = instance;
    return 1;
}

static wchar_t* to_wide(const char* text) {
    static const wchar_t fallback[] = L"Vyx";
    if (!text || !*text) {
        wchar_t* out = (wchar_t*)malloc(sizeof(fallback));
        if (out) memcpy(out, fallback, sizeof(fallback));
        return out;
    }
    int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    if (length <= 1) {
        wchar_t* out = (wchar_t*)malloc(sizeof(fallback));
        if (out) memcpy(out, fallback, sizeof(fallback));
        return out;
    }
    wchar_t* out = (wchar_t*)malloc((size_t)length * sizeof(wchar_t));
    if (!out) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out, length);
    return out;
}

static void release_gpu_meshes(GfxApp* app) {
    for (size_t i = 0; i < app->gpu_mesh_count; ++i) {
        GpuMesh* mesh = &app->gpu_meshes[i];
        if (mesh->used) {
            if (mesh->vertex_buffer) ID3D11Buffer_Release(mesh->vertex_buffer);
            if (mesh->index_buffer) ID3D11Buffer_Release(mesh->index_buffer);
        }
    }
    free(app->gpu_meshes);
    app->gpu_meshes = NULL;
    app->gpu_mesh_count = 0;
    app->gpu_mesh_capacity = 0;
}

static void release_d3d(GfxApp* app) {
    release_gpu_meshes(app);
    if (app->context) {
        ID3D11DeviceContext_ClearState(app->context);
        ID3D11DeviceContext_Flush(app->context);
    }
    free(app->ui_batch);
    app->ui_batch = NULL;
    app->ui_batch_count = 0;
    free(app->instance_batch);
    app->instance_batch = NULL;
    app->instance_count = 0;
    app->instance_mesh_handle = 0;
    app->instance_camera_handle = 0;
    if (app->instance_buffer) { ID3D11Buffer_Release(app->instance_buffer); app->instance_buffer = NULL; }
    if (app->ui_vertex_buffer) { ID3D11Buffer_Release(app->ui_vertex_buffer); app->ui_vertex_buffer = NULL; }
    if (app->constant_buffer) { ID3D11Buffer_Release(app->constant_buffer); app->constant_buffer = NULL; }
    if (app->input_layout_instanced) { ID3D11InputLayout_Release(app->input_layout_instanced); app->input_layout_instanced = NULL; }
    if (app->input_layout) { ID3D11InputLayout_Release(app->input_layout); app->input_layout = NULL; }
    if (app->vertex_shader_instanced) { ID3D11VertexShader_Release(app->vertex_shader_instanced); app->vertex_shader_instanced = NULL; }
    if (app->vertex_shader) { ID3D11VertexShader_Release(app->vertex_shader); app->vertex_shader = NULL; }
    if (app->pixel_shader_instanced) { ID3D11PixelShader_Release(app->pixel_shader_instanced); app->pixel_shader_instanced = NULL; }
    if (app->pixel_shader_flat) { ID3D11PixelShader_Release(app->pixel_shader_flat); app->pixel_shader_flat = NULL; }
    if (app->pixel_shader_unlit) { ID3D11PixelShader_Release(app->pixel_shader_unlit); app->pixel_shader_unlit = NULL; }
    if (app->pixel_shader) { ID3D11PixelShader_Release(app->pixel_shader); app->pixel_shader = NULL; }
    if (app->rasterizer_state) { ID3D11RasterizerState_Release(app->rasterizer_state); app->rasterizer_state = NULL; }
    if (app->depth_state_2d) { ID3D11DepthStencilState_Release(app->depth_state_2d); app->depth_state_2d = NULL; }
    if (app->depth_state) { ID3D11DepthStencilState_Release(app->depth_state); app->depth_state = NULL; }
    if (app->dsv) { ID3D11DepthStencilView_Release(app->dsv); app->dsv = NULL; }
    if (app->rtv) { ID3D11RenderTargetView_Release(app->rtv); app->rtv = NULL; }
    if (app->swap_chain) { IDXGISwapChain_Release(app->swap_chain); app->swap_chain = NULL; }
    if (app->context) { ID3D11DeviceContext_Release(app->context); app->context = NULL; }
    if (app->device) { ID3D11Device_Release(app->device); app->device = NULL; }
    if (app->hwnd && IsWindow(app->hwnd)) DestroyWindow(app->hwnd);
    app->hwnd = NULL;
}

static int compile_shader(const char* entry_point, const char* target, ID3DBlob** blob) {
    ID3DBlob* errors = NULL;
    HRESULT hr = D3DCompile(kHlslSource, strlen(kHlslSource), NULL, NULL, NULL, entry_point,
                            target, D3DCOMPILE_ENABLE_STRICTNESS, 0, blob, &errors);
    if (FAILED(hr)) {
        if (errors) {
            size_t length = ID3D10Blob_GetBufferSize(errors);
            const char* message = (const char*)ID3D10Blob_GetBufferPointer(errors);
            char* text = (char*)malloc(length + 1);
            if (text) {
                memcpy(text, message, length);
                text[length] = '\0';
                set_error(text);
                free(text);
            }
            ID3D10Blob_Release(errors);
        } else {
            set_error_hr("shader compile failed (", hr);
            char* joined = (char*)malloc(strlen(last_error_text ? last_error_text : "") + 2);
            if (joined) {
                sprintf(joined, "%s)", last_error_text ? last_error_text : "");
                set_error(joined);
                free(joined);
            }
        }
        return 0;
    }
    if (errors) ID3D10Blob_Release(errors);
    return 1;
}

static int create_render_resources(GfxApp* app, int width, int height) {
    D3D11_TEXTURE2D_DESC depth_desc;
    memset(&depth_desc, 0, sizeof(depth_desc));
    depth_desc.Width = (UINT)width;
    depth_desc.Height = (UINT)height;
    depth_desc.MipLevels = 1;
    depth_desc.ArraySize = 1;
    depth_desc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depth_desc.SampleDesc.Count = 1;
    depth_desc.Usage = D3D11_USAGE_DEFAULT;
    depth_desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ID3D11Texture2D* depth_texture = NULL;
    HRESULT hr = ID3D11Device_CreateTexture2D(app->device, &depth_desc, NULL, &depth_texture);
    if (FAILED(hr)) {
        set_error_hr("cannot create depth texture (", hr);
        return 0;
    }
    hr = ID3D11Device_CreateDepthStencilView(app->device, (ID3D11Resource*)depth_texture, NULL,
                                             &app->dsv);
    ID3D11Texture2D_Release(depth_texture);
    if (FAILED(hr)) {
        set_error_hr("cannot create depth view (", hr);
        return 0;
    }

    D3D11_DEPTH_STENCIL_DESC depth_state_desc;
    memset(&depth_state_desc, 0, sizeof(depth_state_desc));
    depth_state_desc.DepthEnable = TRUE;
    depth_state_desc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    depth_state_desc.DepthFunc = D3D11_COMPARISON_LESS;
    hr = ID3D11Device_CreateDepthStencilState(app->device, &depth_state_desc, &app->depth_state);
    if (FAILED(hr)) {
        set_error_hr("cannot create depth state (", hr);
        return 0;
    }

    D3D11_DEPTH_STENCIL_DESC depth_2d_desc;
    memset(&depth_2d_desc, 0, sizeof(depth_2d_desc));
    depth_2d_desc.DepthEnable = FALSE;
    depth_2d_desc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    depth_2d_desc.DepthFunc = D3D11_COMPARISON_ALWAYS;
    hr = ID3D11Device_CreateDepthStencilState(app->device, &depth_2d_desc, &app->depth_state_2d);
    if (FAILED(hr)) {
        set_error_hr("cannot create 2D depth state (", hr);
        return 0;
    }

    D3D11_RASTERIZER_DESC rasterizer_desc;
    memset(&rasterizer_desc, 0, sizeof(rasterizer_desc));
    rasterizer_desc.FillMode = D3D11_FILL_SOLID;
    rasterizer_desc.CullMode = D3D11_CULL_NONE;
    rasterizer_desc.DepthClipEnable = TRUE;
    hr = ID3D11Device_CreateRasterizerState(app->device, &rasterizer_desc, &app->rasterizer_state);
    if (FAILED(hr)) {
        set_error_hr("cannot create rasterizer state (", hr);
        return 0;
    }

    ID3DBlob* vertex_blob = NULL;
    ID3DBlob* pixel_blob = NULL;
    if (!compile_shader("vs_main", "vs_5_0", &vertex_blob)) return 0;
    if (!compile_shader("ps_main", "ps_5_0", &pixel_blob)) {
        ID3D10Blob_Release(vertex_blob);
        return 0;
    }

    hr = ID3D11Device_CreateVertexShader(app->device, ID3D10Blob_GetBufferPointer(vertex_blob),
                                         ID3D10Blob_GetBufferSize(vertex_blob), NULL,
                                         &app->vertex_shader);
    if (FAILED(hr)) {
        ID3D10Blob_Release(vertex_blob);
        ID3D10Blob_Release(pixel_blob);
        set_error_hr("cannot create vertex shader (", hr);
        return 0;
    }
    hr = ID3D11Device_CreatePixelShader(app->device, ID3D10Blob_GetBufferPointer(pixel_blob),
                                        ID3D10Blob_GetBufferSize(pixel_blob), NULL,
                                        &app->pixel_shader);
    if (FAILED(hr)) {
        ID3D10Blob_Release(vertex_blob);
        ID3D10Blob_Release(pixel_blob);
        set_error_hr("cannot create pixel shader (", hr);
        return 0;
    }

    ID3DBlob* unlit_blob = NULL;
    if (!compile_shader("ps_unlit", "ps_5_0", &unlit_blob)) {
        ID3D10Blob_Release(vertex_blob);
        ID3D10Blob_Release(pixel_blob);
        return 0;
    }
    hr = ID3D11Device_CreatePixelShader(app->device, ID3D10Blob_GetBufferPointer(unlit_blob),
                                        ID3D10Blob_GetBufferSize(unlit_blob), NULL,
                                        &app->pixel_shader_unlit);
    ID3D10Blob_Release(unlit_blob);
    if (FAILED(hr)) {
        ID3D10Blob_Release(vertex_blob);
        ID3D10Blob_Release(pixel_blob);
        set_error_hr("cannot create unlit pixel shader (", hr);
        return 0;
    }

    ID3DBlob* flat_blob = NULL;
    if (!compile_shader("ps_flat", "ps_5_0", &flat_blob)) {
        ID3D10Blob_Release(vertex_blob);
        ID3D10Blob_Release(pixel_blob);
        return 0;
    }
    hr = ID3D11Device_CreatePixelShader(app->device, ID3D10Blob_GetBufferPointer(flat_blob),
                                        ID3D10Blob_GetBufferSize(flat_blob), NULL,
                                        &app->pixel_shader_flat);
    ID3D10Blob_Release(flat_blob);
    if (FAILED(hr)) {
        ID3D10Blob_Release(vertex_blob);
        ID3D10Blob_Release(pixel_blob);
        set_error_hr("cannot create flat pixel shader (", hr);
        return 0;
    }

    const D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    hr = ID3D11Device_CreateInputLayout(app->device, layout, 3,
                                        ID3D10Blob_GetBufferPointer(vertex_blob),
                                        ID3D10Blob_GetBufferSize(vertex_blob),
                                        &app->input_layout);
    ID3D10Blob_Release(vertex_blob);
    ID3D10Blob_Release(pixel_blob);
    if (FAILED(hr)) {
        set_error_hr("cannot create input layout (", hr);
        return 0;
    }

    ID3DBlob* inst_vertex_blob = NULL;
    ID3DBlob* inst_pixel_blob = NULL;
    if (!compile_shader("vs_inst", "vs_5_0", &inst_vertex_blob)) return 0;
    if (!compile_shader("ps_inst", "ps_5_0", &inst_pixel_blob)) {
        ID3D10Blob_Release(inst_vertex_blob);
        return 0;
    }
    hr = ID3D11Device_CreateVertexShader(app->device,
                                         ID3D10Blob_GetBufferPointer(inst_vertex_blob),
                                         ID3D10Blob_GetBufferSize(inst_vertex_blob), NULL,
                                         &app->vertex_shader_instanced);
    if (FAILED(hr)) {
        ID3D10Blob_Release(inst_vertex_blob);
        ID3D10Blob_Release(inst_pixel_blob);
        set_error_hr("cannot create instanced vertex shader (", hr);
        return 0;
    }
    hr = ID3D11Device_CreatePixelShader(app->device,
                                        ID3D10Blob_GetBufferPointer(inst_pixel_blob),
                                        ID3D10Blob_GetBufferSize(inst_pixel_blob), NULL,
                                        &app->pixel_shader_instanced);
    if (FAILED(hr)) {
        ID3D10Blob_Release(inst_vertex_blob);
        ID3D10Blob_Release(inst_pixel_blob);
        set_error_hr("cannot create instanced pixel shader (", hr);
        return 0;
    }
    const D3D11_INPUT_ELEMENT_DESC inst_layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 4, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"TEXCOORD", 5, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 64, D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    hr = ID3D11Device_CreateInputLayout(app->device, inst_layout, 8,
                                        ID3D10Blob_GetBufferPointer(inst_vertex_blob),
                                        ID3D10Blob_GetBufferSize(inst_vertex_blob),
                                        &app->input_layout_instanced);
    ID3D10Blob_Release(inst_vertex_blob);
    ID3D10Blob_Release(inst_pixel_blob);
    if (FAILED(hr)) {
        set_error_hr("cannot create instanced input layout (", hr);
        return 0;
    }

    D3D11_BUFFER_DESC constant_desc;
    memset(&constant_desc, 0, sizeof(constant_desc));
    constant_desc.ByteWidth = sizeof(DrawConstants);
    constant_desc.Usage = D3D11_USAGE_DYNAMIC;
    constant_desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    constant_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = ID3D11Device_CreateBuffer(app->device, &constant_desc, NULL, &app->constant_buffer);
    if (FAILED(hr)) {
        set_error_hr("cannot create constant buffer (", hr);
        return 0;
    }

    D3D11_BUFFER_DESC ui_desc;
    memset(&ui_desc, 0, sizeof(ui_desc));
    ui_desc.ByteWidth = (UINT)(kUiBatchCapacity * sizeof(Vertex));
    ui_desc.Usage = D3D11_USAGE_DYNAMIC;
    ui_desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    ui_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = ID3D11Device_CreateBuffer(app->device, &ui_desc, NULL, &app->ui_vertex_buffer);
    if (FAILED(hr)) {
        set_error_hr("cannot create 2D vertex buffer (", hr);
        return 0;
    }
    app->ui_batch = (Vertex*)malloc((size_t)kUiBatchCapacity * sizeof(Vertex));
    if (!app->ui_batch) {
        set_error("out of memory");
        return 0;
    }
    D3D11_BUFFER_DESC instance_desc;
    memset(&instance_desc, 0, sizeof(instance_desc));
    instance_desc.ByteWidth = (UINT)(kInstanceBatchCapacity * sizeof(InstanceData));
    instance_desc.Usage = D3D11_USAGE_DYNAMIC;
    instance_desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    instance_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = ID3D11Device_CreateBuffer(app->device, &instance_desc, NULL, &app->instance_buffer);
    if (FAILED(hr)) {
        set_error_hr("cannot create instance buffer (", hr);
        return 0;
    }
    app->instance_batch = (InstanceData*)malloc((size_t)kInstanceBatchCapacity * sizeof(InstanceData));
    if (!app->instance_batch) {
        set_error("out of memory");
        return 0;
    }
    return 1;
}

static GpuMesh* ensure_gpu_mesh(GfxApp* app, int mesh_handle) {
    for (size_t i = 0; i < app->gpu_mesh_count; ++i) {
        if (app->gpu_meshes[i].used && app->gpu_meshes[i].mesh_handle == mesh_handle) {
            return &app->gpu_meshes[i];
        }
    }
    const MeshData* data = &meshes[(size_t)mesh_handle];
    GpuMesh gpu;
    memset(&gpu, 0, sizeof(gpu));
    gpu.mesh_handle = mesh_handle;

    D3D11_BUFFER_DESC vertex_desc;
    memset(&vertex_desc, 0, sizeof(vertex_desc));
    vertex_desc.ByteWidth = (UINT)(data->vertex_count * sizeof(Vertex));
    vertex_desc.Usage = D3D11_USAGE_IMMUTABLE;
    vertex_desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertex_data;
    memset(&vertex_data, 0, sizeof(vertex_data));
    vertex_data.pSysMem = data->vertices;
    HRESULT hr = ID3D11Device_CreateBuffer(app->device, &vertex_desc, &vertex_data,
                                           &gpu.vertex_buffer);
    if (FAILED(hr)) {
        set_error_hr("cannot create vertex buffer (", hr);
        return NULL;
    }

    D3D11_BUFFER_DESC index_desc;
    memset(&index_desc, 0, sizeof(index_desc));
    index_desc.ByteWidth = (UINT)(data->index_count * sizeof(uint32_t));
    index_desc.Usage = D3D11_USAGE_IMMUTABLE;
    index_desc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA index_data;
    memset(&index_data, 0, sizeof(index_data));
    index_data.pSysMem = data->indices;
    hr = ID3D11Device_CreateBuffer(app->device, &index_desc, &index_data, &gpu.index_buffer);
    if (FAILED(hr)) {
        ID3D11Buffer_Release(gpu.vertex_buffer);
        set_error_hr("cannot create index buffer (", hr);
        return NULL;
    }
    gpu.index_count = (UINT)data->index_count;
    gpu.used = 1;
    if (app->gpu_mesh_count == app->gpu_mesh_capacity) {
        size_t next = app->gpu_mesh_capacity ? app->gpu_mesh_capacity * 2 : 4;
        GpuMesh* grown = (GpuMesh*)realloc(app->gpu_meshes, next * sizeof(GpuMesh));
        if (!grown) {
            ID3D11Buffer_Release(gpu.vertex_buffer);
            ID3D11Buffer_Release(gpu.index_buffer);
            set_error("out of memory");
            return NULL;
        }
        app->gpu_meshes = grown;
        app->gpu_mesh_capacity = next;
    }
    app->gpu_meshes[app->gpu_mesh_count++] = gpu;
    return &app->gpu_meshes[app->gpu_mesh_count - 1];
}

static int upload_constants(GfxApp* app, const DrawConstants* constants) {
    D3D11_MAPPED_SUBRESOURCE mapped;
    memset(&mapped, 0, sizeof(mapped));
    HRESULT hr = ID3D11DeviceContext_Map(app->context, (ID3D11Resource*)app->constant_buffer, 0,
                                         D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) {
        set_error_hr("cannot map constant buffer (", hr);
        return 0;
    }
    memcpy(mapped.pData, constants, sizeof(*constants));
    ID3D11DeviceContext_Unmap(app->context, (ID3D11Resource*)app->constant_buffer, 0);
    return 1;
}

static void flush_ui_batch(GfxApp* app) {
    if (!app || app->backend != kBackendD3d11 || app->ui_batch_count == 0) return;
    if (!app->context || !app->input_layout || !app->vertex_shader ||
        !app->pixel_shader_unlit || !app->constant_buffer || !app->ui_vertex_buffer) {
        app->ui_batch_count = 0;
        return;
    }
    D3D11_MAPPED_SUBRESOURCE mapped;
    memset(&mapped, 0, sizeof(mapped));
    HRESULT hr = ID3D11DeviceContext_Map(app->context, (ID3D11Resource*)app->ui_vertex_buffer, 0,
                                         D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) {
        set_error_hr("cannot map 2D vertex buffer (", hr);
        app->ui_batch_count = 0;
        return;
    }
    memcpy(mapped.pData, app->ui_batch, app->ui_batch_count * sizeof(Vertex));
    ID3D11DeviceContext_Unmap(app->context, (ID3D11Resource*)app->ui_vertex_buffer, 0);

    DrawConstants constants;
    memset(&constants, 0, sizeof(constants));
    constants.world_view_proj[0] = 1.0f;
    constants.world_view_proj[5] = 1.0f;
    constants.world_view_proj[10] = 1.0f;
    constants.world_view_proj[15] = 1.0f;
    if (!upload_constants(app, &constants)) {
        app->ui_batch_count = 0;
        return;
    }
    const UINT vertex_count = (UINT)app->ui_batch_count;
    app->ui_batch_count = 0;
    ID3D11DeviceContext_IASetInputLayout(app->context, app->input_layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(app->context,
                                               D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(Vertex);
    const UINT offset = 0;
    ID3D11DeviceContext_IASetVertexBuffers(app->context, 0, 1, &app->ui_vertex_buffer, &stride,
                                           &offset);
    ID3D11DeviceContext_VSSetShader(app->context, app->vertex_shader, NULL, 0);
    ID3D11DeviceContext_PSSetShader(app->context, app->pixel_shader_unlit, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(app->context, 0, 1, &app->constant_buffer);
    ID3D11DeviceContext_PSSetConstantBuffers(app->context, 0, 1, &app->constant_buffer);
    if (app->depth_state_2d) {
        ID3D11DeviceContext_OMSetDepthStencilState(app->context, app->depth_state_2d, 0);
    }
    ID3D11DeviceContext_Draw(app->context, vertex_count, 0);
}

static Vertex d3d_ui_vertex(GfxApp* app, double x, double y, float red, float green, float blue) {
    Vertex vertex;
    memset(&vertex, 0, sizeof(vertex));
    vertex.values[0] = (float)(x / (double)app->width * 2.0 - 1.0);
    vertex.values[1] = (float)(1.0 - y / (double)app->height * 2.0);
    vertex.values[3] = red;
    vertex.values[4] = green;
    vertex.values[5] = blue;
    return vertex;
}

static void append_ui_vertices(GfxApp* app, const Vertex* vertices, size_t count) {
    if (!app->ui_batch || count > (size_t)kUiBatchCapacity) return;
    if (app->ui_batch_count + count > (size_t)kUiBatchCapacity) flush_ui_batch(app);
    memcpy(app->ui_batch + app->ui_batch_count, vertices, count * sizeof(Vertex));
    app->ui_batch_count += count;
}

static void flush_instances(GfxApp* app) {
    if (!app || app->backend != kBackendD3d11 || app->instance_count == 0) return;
    GpuMesh* gpu_mesh = NULL;
    for (size_t i = 0; i < app->gpu_mesh_count; ++i) {
        if (app->gpu_meshes[i].used && app->gpu_meshes[i].mesh_handle == app->instance_mesh_handle) {
            gpu_mesh = &app->gpu_meshes[i];
            break;
        }
    }
    if (!gpu_mesh || !app->context || !app->input_layout_instanced ||
        !app->vertex_shader_instanced || !app->pixel_shader_instanced ||
        !app->instance_buffer || !app->constant_buffer || app->instance_camera_handle <= 0 ||
        app->instance_camera_handle >= (int)camera_count) {
        app->instance_count = 0;
        return;
    }
    D3D11_MAPPED_SUBRESOURCE mapped;
    memset(&mapped, 0, sizeof(mapped));
    HRESULT hr = ID3D11DeviceContext_Map(app->context, (ID3D11Resource*)app->instance_buffer, 0,
                                         D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) {
        set_error_hr("cannot map instance buffer (", hr);
        app->instance_count = 0;
        return;
    }
    memcpy(mapped.pData, app->instance_batch, app->instance_count * sizeof(InstanceData));
    ID3D11DeviceContext_Unmap(app->context, (ID3D11Resource*)app->instance_buffer, 0);

    const Camera* camera = &cameras[app->instance_camera_handle];
    const Mat4 view = look_at_matrix(camera);
    const double aspect = (double)app->width / (double)app->height;
    const Mat4 projection = perspective_matrix(camera->fov_degrees, aspect, camera->near_plane,
                                               camera->far_plane);
    const Mat4 view_projection = multiply_mat4(&view, &projection);
    DrawConstants constants;
    memset(&constants, 0, sizeof(constants));
    memcpy(constants.world_view_proj, view_projection.m, sizeof(constants.world_view_proj));
    constants.light_dir[0] = (float)app->light_dir[0];
    constants.light_dir[1] = (float)app->light_dir[1];
    constants.light_dir[2] = (float)app->light_dir[2];
    constants.light_dir[3] = 0.0f;
    constants.light_color[0] = (float)app->light_color[0];
    constants.light_color[1] = (float)app->light_color[1];
    constants.light_color[2] = (float)app->light_color[2];
    constants.light_color[3] = 1.0f;
    if (!upload_constants(app, &constants)) {
        app->instance_count = 0;
        return;
    }
    const UINT instance_count = (UINT)app->instance_count;
    app->instance_count = 0;
    ID3D11DeviceContext_IASetInputLayout(app->context, app->input_layout_instanced);
    ID3D11DeviceContext_IASetPrimitiveTopology(app->context,
                                               D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11Buffer* buffers[2] = {gpu_mesh->vertex_buffer, app->instance_buffer};
    const UINT strides[2] = {sizeof(Vertex), sizeof(InstanceData)};
    const UINT offsets[2] = {0, 0};
    ID3D11DeviceContext_IASetVertexBuffers(app->context, 0, 2, buffers, strides, offsets);
    ID3D11DeviceContext_IASetIndexBuffer(app->context, gpu_mesh->index_buffer, DXGI_FORMAT_R32_UINT,
                                         0);
    ID3D11DeviceContext_VSSetShader(app->context, app->vertex_shader_instanced, NULL, 0);
    ID3D11DeviceContext_PSSetShader(app->context, app->pixel_shader_instanced, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(app->context, 0, 1, &app->constant_buffer);
    ID3D11DeviceContext_PSSetConstantBuffers(app->context, 0, 1, &app->constant_buffer);
    if (app->depth_state) {
        ID3D11DeviceContext_OMSetDepthStencilState(app->context, app->depth_state, 0);
    }
    ID3D11DeviceContext_DrawIndexedInstanced(app->context, gpu_mesh->index_count, instance_count,
                                             0, 0, 0);
}

static void append_instance(GfxApp* app, int camera_handle, int mesh_handle,
                            const VyxGfxShape* shape) {
    if (!app || app->backend != kBackendD3d11 || !app->context) return;
    if (camera_handle <= 0 || camera_handle >= (int)camera_count) return;
    if (mesh_handle <= 0 || mesh_handle >= (int)mesh_count) return;
    if (!ensure_gpu_mesh(app, mesh_handle)) return;
    if (app->instance_count > 0 &&
        (app->instance_mesh_handle != mesh_handle ||
         app->instance_camera_handle != camera_handle)) {
        flush_instances(app);
    }
    if (app->instance_count >= (size_t)kInstanceBatchCapacity) flush_instances(app);
    if (app->instance_count == 0) {
        app->instance_mesh_handle = mesh_handle;
        app->instance_camera_handle = camera_handle;
    }
    const Mat4 model = shape_matrix(shape);
    InstanceData data;
    memset(&data, 0, sizeof(data));
    memcpy(data.model, model.m, sizeof(data.model));
    data.color[0] = color_channel(shape->red);
    data.color[1] = color_channel(shape->green);
    data.color[2] = color_channel(shape->blue);
    data.color[3] = 1.0f;
    app->instance_batch[app->instance_count++] = data;
}

static void draw_d3d_gpu_mesh(GfxApp* app, const Camera* camera, GpuMesh* gpu_mesh,
                              const float* color, const Mat4* world, int unlit) {
    flush_ui_batch(app);
    flush_instances(app);
    if (!app->context || !app->input_layout || !app->vertex_shader || !app->constant_buffer ||
        (unlit ? !app->pixel_shader_flat : !app->pixel_shader)) {
        return;
    }
    const Mat4 view = look_at_matrix(camera);
    const double aspect = (double)app->width / (double)app->height;
    const Mat4 projection = perspective_matrix(camera->fov_degrees, aspect, camera->near_plane,
                                               camera->far_plane);
    const Mat4 world_view = multiply_mat4(world, &view);
    const Mat4 world_view_projection = multiply_mat4(&world_view, &projection);

    DrawConstants constants;
    memset(&constants, 0, sizeof(constants));
    memcpy(constants.world_view_proj, world_view_projection.m,
           sizeof(constants.world_view_proj));
    constants.material_color[0] = color[0];
    constants.material_color[1] = color[1];
    constants.material_color[2] = color[2];
    constants.material_color[3] = 1.0f;
    constants.light_dir[0] = (float)app->light_dir[0];
    constants.light_dir[1] = (float)app->light_dir[1];
    constants.light_dir[2] = (float)app->light_dir[2];
    constants.light_dir[3] = 0.0f;
    constants.light_color[0] = (float)app->light_color[0];
    constants.light_color[1] = (float)app->light_color[1];
    constants.light_color[2] = (float)app->light_color[2];
    constants.light_color[3] = 1.0f;
    if (!upload_constants(app, &constants)) return;

    ID3D11DeviceContext_IASetInputLayout(app->context, app->input_layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(app->context,
                                               D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(Vertex);
    const UINT offset = 0;
    ID3D11DeviceContext_IASetVertexBuffers(app->context, 0, 1, &gpu_mesh->vertex_buffer, &stride,
                                           &offset);
    ID3D11DeviceContext_IASetIndexBuffer(app->context, gpu_mesh->index_buffer, DXGI_FORMAT_R32_UINT,
                                         0);
    ID3D11DeviceContext_VSSetShader(app->context, app->vertex_shader, NULL, 0);
    ID3D11DeviceContext_PSSetShader(app->context,
                                    unlit ? app->pixel_shader_flat : app->pixel_shader,
                                    NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(app->context, 0, 1, &app->constant_buffer);
    ID3D11DeviceContext_PSSetConstantBuffers(app->context, 0, 1, &app->constant_buffer);
    if (app->depth_state) {
        ID3D11DeviceContext_OMSetDepthStencilState(app->context, app->depth_state, 0);
    }
    ID3D11DeviceContext_DrawIndexed(app->context, gpu_mesh->index_count, 0, 0);
}

static int create_d3d_app(int width, int height, const char* title) {
    HINSTANCE instance = GetModuleHandleW(NULL);
    if (!ensure_window_class(instance)) {
        set_error("cannot register window class");
        return 0;
    }

    GfxApp* app = (GfxApp*)calloc(1, sizeof(GfxApp));
    if (!app) {
        set_error("out of memory");
        return 0;
    }
    app->backend = kBackendD3d11;
    app->width = width;
    app->height = height;
    app->open = 1;
    init_app_state(app);

    RECT rect = {0, 0, width, height};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    wchar_t* wide_title = to_wide(title);
    if (!wide_title) {
        set_error("out of memory");
        free(app);
        return 0;
    }
    app->hwnd = CreateWindowExW(0, L"VyxGfxD3D11Window", wide_title, WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                                rect.bottom - rect.top, NULL, NULL, instance, app);
    free(wide_title);
    if (!app->hwnd) {
        set_error("cannot create window");
        free(app);
        return 0;
    }
    ShowWindow(app->hwnd, SW_SHOW);
    UpdateWindow(app->hwnd);

    DXGI_SWAP_CHAIN_DESC desc;
    memset(&desc, 0, sizeof(desc));
    desc.BufferCount = 2;
    desc.BufferDesc.Width = (UINT)width;
    desc.BufferDesc.Height = (UINT)height;
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.OutputWindow = app->hwnd;
    desc.SampleDesc.Count = 1;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL feature_level;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &desc,
        &app->swap_chain, &app->device, &feature_level, &app->context);
    if (FAILED(hr)) {
        app->swap_chain = NULL;
        app->device = NULL;
        app->context = NULL;
        hr = D3D11CreateDeviceAndSwapChain(
            NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &desc,
            &app->swap_chain, &app->device, &feature_level, &app->context);
    }
    if (FAILED(hr)) {
        set_error_hr("cannot create D3D11 device (", hr);
        release_d3d(app);
        free(app);
        return 0;
    }

    ID3D11Texture2D* back_buffer = NULL;
    hr = IDXGISwapChain_GetBuffer(app->swap_chain, 0, &IID_ID3D11Texture2D,
                                  (void**)&back_buffer);
    if (FAILED(hr) || !back_buffer) {
        set_error_hr("cannot get swap chain buffer (", hr);
        release_d3d(app);
        free(app);
        return 0;
    }
    hr = ID3D11Device_CreateRenderTargetView(app->device, (ID3D11Resource*)back_buffer, NULL,
                                             &app->rtv);
    ID3D11Texture2D_Release(back_buffer);
    if (FAILED(hr)) {
        set_error_hr("cannot create render target view (", hr);
        release_d3d(app);
        free(app);
        return 0;
    }

    if (!create_render_resources(app, width, height)) {
        release_d3d(app);
        free(app);
        return 0;
    }

    int handle = push_app(app);
    if (handle == 0) {
        set_error("out of memory");
        release_d3d(app);
        free(app);
        return 0;
    }
    return handle;
}
#endif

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

struct SdlPresenter {
    SdlApi api;
    void* window;
    void* frame_surface;
};

static void* sdl_load_library(const char* const* names, size_t count) {
#if defined(_WIN32)
    for (size_t i = 0; i < count; ++i) {
        HMODULE handle = LoadLibraryA(names[i]);
        if (handle) return (void*)handle;
    }
#else
    for (size_t i = 0; i < count; ++i) {
        void* handle = dlopen(names[i], RTLD_LAZY | RTLD_LOCAL);
        if (handle) return handle;
    }
#endif
    return NULL;
}

static void sdl_unload_library(void* library) {
    if (!library) return;
#if defined(_WIN32)
    FreeLibrary((HMODULE)library);
#else
    dlclose(library);
#endif
}

static int sdl_bind_symbol(void* library, const char* name, void* target, size_t size) {
#if defined(_WIN32)
    FARPROC proc = GetProcAddress((HMODULE)library, name);
    if (!proc) return 0;
    void* symbol = NULL;
    memcpy(&symbol, &proc, sizeof(symbol));
#else
    void* symbol = dlsym(library, name);
    if (!symbol) return 0;
#endif
    memcpy(target, &symbol, size);
    return 1;
}

#define VYX_SDL_BIND(api, field, symbol_name) \
    sdl_bind_symbol((api)->library, symbol_name, &(api)->field, sizeof((api)->field))

static int sdl_api_load(SdlApi* api) {
    memset(api, 0, sizeof(*api));
#if defined(_WIN32)
    static const char* names[] = {"SDL2.dll"};
#elif defined(__APPLE__)
    static const char* names[] = {
        "libSDL2-2.0.0.dylib",
        "libSDL2.dylib",
        "/Library/Frameworks/SDL2.framework/SDL2",
        "/usr/local/lib/libSDL2-2.0.0.dylib",
        "/opt/homebrew/lib/libSDL2-2.0.0.dylib",
    };
#else
    static const char* names[] = {"libSDL2-2.0.so.0", "libSDL2.so"};
#endif
    api->library = sdl_load_library(names, sizeof(names) / sizeof(names[0]));
    if (!api->library) return 0;
    int ok = 1;
    ok = ok && VYX_SDL_BIND(api, init, "SDL_Init");
    ok = ok && VYX_SDL_BIND(api, quit, "SDL_Quit");
    ok = ok && VYX_SDL_BIND(api, create_window, "SDL_CreateWindow");
    ok = ok && VYX_SDL_BIND(api, destroy_window, "SDL_DestroyWindow");
    ok = ok && VYX_SDL_BIND(api, get_window_surface, "SDL_GetWindowSurface");
    ok = ok && VYX_SDL_BIND(api, create_rgb_surface_from, "SDL_CreateRGBSurfaceFrom");
    ok = ok && VYX_SDL_BIND(api, free_surface, "SDL_FreeSurface");
    ok = ok && VYX_SDL_BIND(api, blit, "SDL_UpperBlit");
    ok = ok && VYX_SDL_BIND(api, update_window_surface, "SDL_UpdateWindowSurface");
    ok = ok && VYX_SDL_BIND(api, poll_event, "SDL_PollEvent");
    if (!ok) {
        sdl_unload_library(api->library);
        api->library = NULL;
        return 0;
    }
    return 1;
}

#undef VYX_SDL_BIND

static int sdl_presenter_open(const char* title, int width, int height, uint8_t* pixels,
                              SdlPresenter** out) {
    SdlApi api;
    if (!sdl_api_load(&api)) return 0;
    if (api.init(0x00000020u) != 0) {
        sdl_unload_library(api.library);
        return 0;
    }
    void* window = api.create_window(title ? title : "Vyx", 0x2FFF0000, 0x2FFF0000, width,
                                     height, 0x00000004u);
    if (!window) {
        api.quit();
        sdl_unload_library(api.library);
        return 0;
    }
    void* surface = api.create_rgb_surface_from(pixels, width, height, 32, width * 4,
                                                0x000000FFu, 0x0000FF00u, 0x00FF0000u,
                                                0xFF000000u);
    if (!surface) {
        api.destroy_window(window);
        api.quit();
        sdl_unload_library(api.library);
        return 0;
    }
    SdlPresenter* presenter = (SdlPresenter*)calloc(1, sizeof(SdlPresenter));
    if (!presenter) {
        api.free_surface(surface);
        api.destroy_window(window);
        api.quit();
        sdl_unload_library(api.library);
        return 0;
    }
    presenter->api = api;
    presenter->window = window;
    presenter->frame_surface = surface;
    *out = presenter;
    return 1;
}

static void sdl_presenter_close(SdlPresenter* presenter) {
    if (!presenter) return;
    presenter->api.free_surface(presenter->frame_surface);
    presenter->api.destroy_window(presenter->window);
    presenter->api.quit();
    sdl_unload_library(presenter->api.library);
    free(presenter);
}

static void sdl_presenter_poll(GfxApp* app) {
    SdlPresenter* presenter = app ? app->presenter : NULL;
    if (!presenter) return;
    union {
        uint64_t align;
        uint8_t bytes[64];
    } event;
    while (presenter->api.poll_event(&event) != 0) {
        uint32_t type = 0;
        memcpy(&type, event.bytes, sizeof(type));
        if (type == 0x00000100u) {
            app->open = 0;
            return;
        }
        if (type == 0x00000300u || type == 0x00000301u) {
            int32_t symbol = 0;
            memcpy(&symbol, event.bytes + 20, sizeof(symbol));
            const int code = key_from_sdl(symbol);
            if (code) app->key_down[code] = type == 0x00000300u ? 1 : 0;
            if (type == 0x00000300u && symbol == 27) {
                app->open = 0;
                return;
            }
        }
        if (type == 0x00000400u) {
            int32_t x = 0;
            int32_t y = 0;
            memcpy(&x, event.bytes + 20, sizeof(x));
            memcpy(&y, event.bytes + 24, sizeof(y));
            update_mouse(app, (double)x, (double)y);
        }
        if (type == 0x00000401u || type == 0x00000402u) {
            uint8_t button = 0;
            memcpy(&button, event.bytes + 16, sizeof(button));
            int code = 0;
            if (button == 1) code = kGfxKeyMouseLeft;
            else if (button == 2) code = kGfxKeyMouseMiddle;
            else if (button == 3) code = kGfxKeyMouseRight;
            if (code) app->key_down[code] = type == 0x00000401u ? 1 : 0;
        }
    }
}

static void sdl_presenter_present(GfxApp* app) {
    SdlPresenter* presenter = app ? app->presenter : NULL;
    if (!presenter) return;
    void* target = presenter->api.get_window_surface(presenter->window);
    if (!target) return;
    presenter->api.blit(presenter->frame_surface, NULL, target, NULL);
    presenter->api.update_window_surface(presenter->window);
}

static void release_soft(GfxApp* app) {
    free(app->pixels);
    free(app->depth);
    app->pixels = NULL;
    app->depth = NULL;
}

static void release_app(GfxApp* app) {
    if (app->presenter) {
        sdl_presenter_close(app->presenter);
        app->presenter = NULL;
    }
    release_soft(app);
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) release_d3d(app);
#endif
    app->open = 0;
}

static int create_software_app(int width, int height, const char* title) {
    GfxApp* app = (GfxApp*)calloc(1, sizeof(GfxApp));
    if (!app) {
        set_error("out of memory");
        return 0;
    }
    app->backend = kBackendSoftware;
    app->width = width;
    app->height = height;
    app->open = 1;
    init_app_state(app);
    const size_t pixel_count = (size_t)width * (size_t)height;
    app->pixels = (uint8_t*)calloc(pixel_count, 4);
    app->depth = (float*)malloc(pixel_count * sizeof(float));
    if (!app->pixels || !app->depth) {
        release_soft(app);
        free(app);
        set_error("out of memory");
        return 0;
    }
    for (size_t i = 0; i < pixel_count; ++i) app->depth[i] = 1.0f;
    const char* headless = getenv("VYX_GFX_HEADLESS");
    if (!headless || !*headless) {
        SdlPresenter* presenter = NULL;
        if (sdl_presenter_open(title, width, height, app->pixels, &presenter)) {
            app->presenter = presenter;
        }
    }
    int handle = push_app(app);
    if (handle == 0) {
        release_soft(app);
        free(app);
        set_error("out of memory");
        return 0;
    }
    return handle;
}

int vyx_gfx_create(int width, int height, const char* title, const char* backend) {
    clear_error();
    if (width <= 0 || height <= 0) {
        set_error("window size must be positive");
        return 0;
    }
    char backend_name[64];
    const char* source_backend = backend ? backend : "auto";
    size_t backend_length = strlen(source_backend);
    if (backend_length >= sizeof(backend_name)) {
        set_error("unsupported graphics backend");
        return 0;
    }
    for (size_t i = 0; i < backend_length; ++i) {
        backend_name[i] = (char)tolower((unsigned char)source_backend[i]);
    }
    backend_name[backend_length] = '\0';
    const int automatic = strcmp(backend_name, "auto") == 0;
    const int want_d3d11 = strcmp(backend_name, "d3d11") == 0;
    const int want_software = strcmp(backend_name, "software") == 0;
    if (!automatic && !want_d3d11 && !want_software) {
        set_error_text("unsupported graphics backend '", backend_name);
        char* joined = (char*)malloc(strlen(last_error_text ? last_error_text : "") + 2);
        if (joined) {
            sprintf(joined, "%s'", last_error_text ? last_error_text : "");
            set_error(joined);
            free(joined);
        }
        return 0;
    }
    if (want_d3d11 || automatic) {
#if defined(_WIN32)
        int handle = create_d3d_app(width, height, title);
        if (handle != 0) return handle;
        if (want_d3d11) return 0;
        clear_error();
#else
        if (want_d3d11) {
            set_error("d3d11 backend requires Windows");
            return 0;
        }
#endif
    }
    return create_software_app(width, height, title);
}

void vyx_gfx_begin_frame(int app_handle) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    const double now = monotonic_seconds();
    app->delta_time = now - app->last_frame_time;
    app->last_frame_time = now;
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        pump_d3d_messages(app);
        app->ui_batch_count = 0;
        app->instance_count = 0;
        app->instance_mesh_handle = 0;
        app->instance_camera_handle = 0;
        if (!app->context || !app->rtv) return;
        D3D11_VIEWPORT viewport;
        memset(&viewport, 0, sizeof(viewport));
        viewport.Width = (float)app->width;
        viewport.Height = (float)app->height;
        viewport.MaxDepth = 1.0f;
        ID3D11DeviceContext_RSSetViewports(app->context, 1, &viewport);
        ID3D11DeviceContext_OMSetRenderTargets(app->context, 1, &app->rtv, app->dsv);
        if (app->depth_state) {
            ID3D11DeviceContext_OMSetDepthStencilState(app->context, app->depth_state, 0);
        }
        if (app->rasterizer_state) {
            ID3D11DeviceContext_RSSetState(app->context, app->rasterizer_state);
        }
        if (app->dsv) {
            ID3D11DeviceContext_ClearDepthStencilView(app->context, app->dsv, D3D11_CLEAR_DEPTH,
                                                      1.0f, 0);
        }
        return;
    }
#endif
    if (app->backend == kBackendSoftware) {
        sdl_presenter_poll(app);
        soft_begin_frame(app);
    }
}

void vyx_gfx_clear(int app_handle, double red, double green, double blue, double alpha) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        flush_ui_batch(app);
        flush_instances(app);
        if (!app->context || !app->rtv) return;
        const float color[4] = {
            color_channel(red), color_channel(green), color_channel(blue), color_channel(alpha),
        };
        ID3D11DeviceContext_ClearRenderTargetView(app->context, app->rtv, color);
        return;
    }
#endif
    if (app->backend == kBackendSoftware) soft_clear(app, red, green, blue, alpha);
}

void vyx_gfx_end_frame(int app_handle) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        flush_ui_batch(app);
        flush_instances(app);
        if (!app->swap_chain) return;
        const HRESULT hr = IDXGISwapChain_Present(app->swap_chain, 1, 0);
        if (FAILED(hr)) set_error_hr("cannot present frame (", hr);
        return;
    }
#endif
    if (app->backend == kBackendSoftware) {
        sdl_presenter_present(app);
    }
}

int vyx_gfx_should_close(int app_handle) {
    GfxApp* app = find_app(app_handle);
    if (!app) return 1;
    return !app->open;
}

void vyx_gfx_destroy(int app_handle) {
    if (app_handle <= 0 || app_handle >= (int)app_count) return;
    GfxApp* app = apps[app_handle];
    if (!app) return;
    release_app(app);
    free(app);
    apps[app_handle] = NULL;
}

void vyx_gfx_shutdown(void) {
    for (size_t i = 1; i < app_count; ++i) {
        if (apps && apps[i]) {
            release_app(apps[i]);
            free(apps[i]);
        }
    }
    app_count = 1;
    if (apps && app_capacity > 0) apps[0] = NULL;
    for (size_t i = 1; i < mesh_count; ++i) {
        free(meshes[i].vertices);
        free(meshes[i].indices);
    }
    mesh_count = 1;
    memset(shape_mesh_handles, 0, sizeof(shape_mesh_handles));
    if (meshes && mesh_capacity > 0) memset(&meshes[0], 0, sizeof(MeshData));
    material_count = 1;
    if (materials && material_capacity > 0) memset(&materials[0], 0, sizeof(Material));
    camera_count = 1;
    if (cameras && camera_capacity > 0) memset(&cameras[0], 0, sizeof(Camera));
    clear_error();
}

const char* vyx_gfx_last_error(void) {
    return last_error_text ? last_error_text : "";
}

const char* vyx_gfx_backend(int app_handle) {
    GfxApp* app = find_app(app_handle);
    if (!app) return "";
    return app->backend == kBackendD3d11 ? "d3d11" : "software";
}

int vyx_gfx_width(int app_handle) {
    GfxApp* app = find_app(app_handle);
    return app ? app->width : 0;
}

int vyx_gfx_height(int app_handle) {
    GfxApp* app = find_app(app_handle);
    return app ? app->height : 0;
}

const uint8_t* vyx_gfx_pixels(int app_handle) {
    GfxApp* app = find_app(app_handle);
    if (!app || app->backend != kBackendSoftware) return NULL;
    return app->pixels;
}

int vyx_gfx_save_bmp(int app_handle, const char* path) {
    GfxApp* app = find_app(app_handle);
    if (!app || app->backend != kBackendSoftware) {
        set_error("save_bmp requires a software backend");
        return 0;
    }
    if (!soft_save_bmp(app, path)) {
        set_error("cannot write bmp file");
        return 0;
    }
    return 1;
}

int vyx_gfx_create_camera(double fov_degrees, double near_plane, double far_plane) {
    clear_error();
    if (fov_degrees <= 1.0 || fov_degrees >= 179.0) {
        set_error("camera field of view must be between 1 and 179 degrees");
        return 0;
    }
    if (near_plane <= 0.0 || far_plane <= near_plane) {
        set_error("camera near plane must be positive and smaller than the far plane");
        return 0;
    }
    Camera camera;
    memset(&camera, 0, sizeof(camera));
    camera.fov_degrees = fov_degrees;
    camera.near_plane = near_plane;
    camera.far_plane = far_plane;
    camera.eye[0] = 0.0;
    camera.eye[1] = 0.0;
    camera.eye[2] = -5.0;
    camera.target[0] = 0.0;
    camera.target[1] = 0.0;
    camera.target[2] = 0.0;
    int handle = push_camera(&camera);
    if (handle == 0) {
        set_error("out of memory");
        return 0;
    }
    return handle;
}

void vyx_gfx_camera_look_at(int camera_handle, double eye_x, double eye_y, double eye_z,
                            double target_x, double target_y, double target_z) {
    if (camera_handle <= 0 || camera_handle >= (int)camera_count) return;
    Camera* camera = &cameras[camera_handle];
    camera->eye[0] = eye_x;
    camera->eye[1] = eye_y;
    camera->eye[2] = eye_z;
    camera->target[0] = target_x;
    camera->target[1] = target_y;
    camera->target[2] = target_z;
}

int vyx_gfx_create_mesh(const float* vertices, int vertex_count, const uint32_t* indices,
                        int index_count) {
    clear_error();
    if (!vertices || !indices || vertex_count <= 0 || index_count < 3 || index_count % 3 != 0) {
        set_error("mesh needs vertices and triangle indices");
        return 0;
    }
    for (int i = 0; i < index_count; ++i) {
        if (indices[i] >= (uint32_t)vertex_count) {
            set_error("mesh index is out of range");
            return 0;
        }
    }
    MeshData mesh;
    memset(&mesh, 0, sizeof(mesh));
    mesh.vertices = (Vertex*)malloc((size_t)vertex_count * sizeof(Vertex));
    mesh.indices = (uint32_t*)malloc((size_t)index_count * sizeof(uint32_t));
    if (!mesh.vertices || !mesh.indices) {
        free(mesh.vertices);
        free(mesh.indices);
        set_error("out of memory");
        return 0;
    }
    memcpy(mesh.vertices, vertices, (size_t)vertex_count * 8 * sizeof(float));
    memcpy(mesh.indices, indices, (size_t)index_count * sizeof(uint32_t));
    mesh.vertex_count = (size_t)vertex_count;
    mesh.index_count = (size_t)index_count;
    int handle = push_mesh(&mesh);
    if (handle == 0) {
        free(mesh.vertices);
        free(mesh.indices);
        set_error("out of memory");
        return 0;
    }
    return handle;
}

int vyx_gfx_create_cube_mesh(double size) {
    clear_error();
    if (size <= 0.0) {
        set_error("cube size must be positive");
        return 0;
    }
    float vertices[24 * 8];
    uint32_t indices[36];
    size_t vertex_rows = 0;
    fill_cube_vertices(vertices, (float)size * 0.5f, &vertex_rows);
    fill_cube_indices(indices);
    return vyx_gfx_create_mesh(vertices, (int)vertex_rows, indices, 36);
}

int vyx_gfx_create_lit_material(double red, double green, double blue) {
    clear_error();
    Material material;
    memset(&material, 0, sizeof(material));
    material.color[0] = color_channel(red);
    material.color[1] = color_channel(green);
    material.color[2] = color_channel(blue);
    material.unlit = 0;
    material.used = 1;
    int handle = push_material(&material);
    if (handle == 0) {
        set_error("out of memory");
        return 0;
    }
    return handle;
}

static void draw_mesh_world(GfxApp* app, int camera_handle, int mesh_handle,
                            const float* color, const Mat4* world, int unlit) {
    if (!app || camera_handle <= 0 || camera_handle >= (int)camera_count) return;
    if (mesh_handle <= 0 || mesh_handle >= (int)mesh_count) return;
    if (!meshes[mesh_handle].vertices || !meshes[mesh_handle].indices) return;
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        if (!app->context) return;
        GpuMesh* gpu_mesh = ensure_gpu_mesh(app, mesh_handle);
        if (!gpu_mesh) return;
        draw_d3d_gpu_mesh(app, &cameras[camera_handle], gpu_mesh, color, world, unlit);
        return;
    }
#endif
    if (app->backend == kBackendSoftware) {
        soft_draw_mesh(app, &cameras[camera_handle], &meshes[mesh_handle], color, world, unlit);
    }
}

static void draw_mesh_colored(GfxApp* app, int camera_handle, int mesh_handle,
                              const float* color, double x, double y, double z, double sx,
                              double sy, double sz, int unlit) {
    const Mat4 world = scale_translation_matrix(x, y, z, sx, sy, sz);
    draw_mesh_world(app, camera_handle, mesh_handle, color, &world, unlit);
}

void vyx_gfx_draw(int app_handle, int camera_handle, int mesh_handle, int material_handle,
                  double x, double y, double z) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    if (mesh_handle <= 0 || mesh_handle >= (int)mesh_count) return;
    if (material_handle <= 0 || material_handle >= (int)material_count) return;
    if (!materials[material_handle].used) return;
    draw_mesh_colored(app, camera_handle, mesh_handle, materials[material_handle].color, x, y, z,
                      1.0, 1.0, 1.0, materials[material_handle].unlit);
}

void vyx_gfx_cube(int app_handle, int camera_handle, double x, double y, double z,
                  double size, double red, double green, double blue) {
    if (size <= 0.0) {
        set_error("cube size must be positive");
        return;
    }
    VyxGfxShape shape;
    memset(&shape, 0, sizeof(shape));
    shape.x = x;
    shape.y = y;
    shape.z = z;
    shape.sx = size;
    shape.sy = size;
    shape.sz = size;
    shape.red = red;
    shape.green = green;
    shape.blue = blue;
    vyx_gfx_shape(app_handle, camera_handle, VYX_GFX_CUBE, &shape);
}

void vyx_gfx_shape(int app_handle, int camera_handle, int kind, const VyxGfxShape* shape) {
    GfxApp* app = find_app(app_handle);
    if (!app || !shape) return;
    if (kind < 0 || kind >= VYX_GFX_SHAPE_COUNT) return;
    if (camera_handle <= 0 || camera_handle >= (int)camera_count) return;
    int mesh_handle = builtin_mesh_handle(kind);
    if (mesh_handle == 0) return;
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        flush_ui_batch(app);
        append_instance(app, camera_handle, mesh_handle, shape);
        return;
    }
#endif
    if (app->backend == kBackendSoftware) {
        const float color[3] = {color_channel(shape->red), color_channel(shape->green),
                                color_channel(shape->blue)};
        const Mat4 world = shape_matrix(shape);
        draw_mesh_world(app, camera_handle, mesh_handle, color, &world, 0);
    }
}

void vyx_gfx_circle(int app_handle, double cx, double cy, double radius,
                    double red, double green, double blue) {
    GfxApp* app = find_app(app_handle);
    if (!app || radius <= 0.0) return;
    const float r = color_channel(red);
    const float g = color_channel(green);
    const float b = color_channel(blue);
    const int segments = 48;
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        flush_instances(app);
        Vertex vertices[3 * 48];
        for (int i = 0; i < segments; ++i) {
            const double a0 = 2.0 * kPi * (double)i / (double)segments;
            const double a1 = 2.0 * kPi * (double)(i + 1) / (double)segments;
            vertices[i * 3 + 0] = d3d_ui_vertex(app, cx, cy, r, g, b);
            vertices[i * 3 + 1] = d3d_ui_vertex(app, cx + cos(a0) * radius,
                                                 cy + sin(a0) * radius, r, g, b);
            vertices[i * 3 + 2] = d3d_ui_vertex(app, cx + cos(a1) * radius,
                                                 cy + sin(a1) * radius, r, g, b);
        }
        append_ui_vertices(app, vertices, (size_t)(segments * 3));
        return;
    }
#endif
    if (app->backend == kBackendSoftware) {
        for (int i = 0; i < segments; ++i) {
            const double a0 = 2.0 * kPi * (double)i / (double)segments;
            const double a1 = 2.0 * kPi * (double)(i + 1) / (double)segments;
            const double points[3][2] = {
                {cx, cy},
                {cx + cos(a0) * radius, cy + sin(a0) * radius},
                {cx + cos(a1) * radius, cy + sin(a1) * radius},
            };
            soft_fill_triangle(app, points, r, g, b);
        }
    }
}

void vyx_gfx_ring(int app_handle, double cx, double cy, double inner_radius, double outer_radius,
                  double red, double green, double blue) {
    GfxApp* app = find_app(app_handle);
    if (!app || outer_radius <= 0.0 || inner_radius < 0.0 || inner_radius >= outer_radius) return;
    const float r = color_channel(red);
    const float g = color_channel(green);
    const float b = color_channel(blue);
    const int segments = 48;
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        flush_instances(app);
        Vertex vertices[6 * 48];
        for (int i = 0; i < segments; ++i) {
            const double a0 = 2.0 * kPi * (double)i / (double)segments;
            const double a1 = 2.0 * kPi * (double)(i + 1) / (double)segments;
            const double outer0_x = cx + cos(a0) * outer_radius;
            const double outer0_y = cy + sin(a0) * outer_radius;
            const double outer1_x = cx + cos(a1) * outer_radius;
            const double outer1_y = cy + sin(a1) * outer_radius;
            const double inner0_x = cx + cos(a0) * inner_radius;
            const double inner0_y = cy + sin(a0) * inner_radius;
            const double inner1_x = cx + cos(a1) * inner_radius;
            const double inner1_y = cy + sin(a1) * inner_radius;
            vertices[i * 6 + 0] = d3d_ui_vertex(app, outer0_x, outer0_y, r, g, b);
            vertices[i * 6 + 1] = d3d_ui_vertex(app, outer1_x, outer1_y, r, g, b);
            vertices[i * 6 + 2] = d3d_ui_vertex(app, inner1_x, inner1_y, r, g, b);
            vertices[i * 6 + 3] = d3d_ui_vertex(app, outer0_x, outer0_y, r, g, b);
            vertices[i * 6 + 4] = d3d_ui_vertex(app, inner1_x, inner1_y, r, g, b);
            vertices[i * 6 + 5] = d3d_ui_vertex(app, inner0_x, inner0_y, r, g, b);
        }
        append_ui_vertices(app, vertices, (size_t)(segments * 6));
        return;
    }
#endif
    if (app->backend == kBackendSoftware) {
        for (int i = 0; i < segments; ++i) {
            const double a0 = 2.0 * kPi * (double)i / (double)segments;
            const double a1 = 2.0 * kPi * (double)(i + 1) / (double)segments;
            const double outer0[2] = {cx + cos(a0) * outer_radius, cy + sin(a0) * outer_radius};
            const double outer1[2] = {cx + cos(a1) * outer_radius, cy + sin(a1) * outer_radius};
            const double inner0[2] = {cx + cos(a0) * inner_radius, cy + sin(a0) * inner_radius};
            const double inner1[2] = {cx + cos(a1) * inner_radius, cy + sin(a1) * inner_radius};
            const double first[3][2] = {
                {outer0[0], outer0[1]}, {outer1[0], outer1[1]}, {inner1[0], inner1[1]},
            };
            const double second[3][2] = {
                {outer0[0], outer0[1]}, {inner1[0], inner1[1]}, {inner0[0], inner0[1]},
            };
            soft_fill_triangle(app, first, r, g, b);
            soft_fill_triangle(app, second, r, g, b);
        }
    }
}

void vyx_gfx_rect(int app_handle, double x, double y, double width, double height,
                  double red, double green, double blue) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    if (width < 0.0) { x += width; width = -width; }
    if (height < 0.0) { y += height; height = -height; }
    const float r = color_channel(red);
    const float g = color_channel(green);
    const float b = color_channel(blue);
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        const Vertex vertices[6] = {
            d3d_ui_vertex(app, x, y, r, g, b),
            d3d_ui_vertex(app, x + width, y, r, g, b),
            d3d_ui_vertex(app, x + width, y + height, r, g, b),
            d3d_ui_vertex(app, x, y, r, g, b),
            d3d_ui_vertex(app, x + width, y + height, r, g, b),
            d3d_ui_vertex(app, x, y + height, r, g, b),
        };
        flush_instances(app);
        append_ui_vertices(app, vertices, 6);
        return;
    }
#endif
    if (app->backend == kBackendSoftware) soft_fill_rect(app, x, y, width, height, r, g, b);
}

void vyx_gfx_line(int app_handle, double x1, double y1, double x2, double y2,
                  double red, double green, double blue) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    const double dx = x2 - x1;
    const double dy = y2 - y1;
    const double length = sqrt(dx * dx + dy * dy);
    if (length < 1e-9) return;
    const float r = color_channel(red);
    const float g = color_channel(green);
    const float b = color_channel(blue);
    const double half = 0.75;
    const double ox = -dy / length * half;
    const double oy = dx / length * half;
    const double points[6][2] = {
        {x1 + ox, y1 + oy}, {x2 + ox, y2 + oy}, {x2 - ox, y2 - oy},
        {x1 + ox, y1 + oy}, {x2 - ox, y2 - oy}, {x1 - ox, y1 - oy},
    };
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        Vertex vertices[6];
        for (int i = 0; i < 6; ++i) {
            vertices[i] = d3d_ui_vertex(app, points[i][0], points[i][1], r, g, b);
        }
        flush_instances(app);
        append_ui_vertices(app, vertices, 6);
        return;
    }
#endif
    if (app->backend == kBackendSoftware) {
        const double first[3][2] = {{points[0][0], points[0][1]}, {points[1][0], points[1][1]},
                                    {points[2][0], points[2][1]}};
        const double second[3][2] = {{points[3][0], points[3][1]}, {points[4][0], points[4][1]},
                                     {points[5][0], points[5][1]}};
        soft_fill_triangle(app, first, r, g, b);
        soft_fill_triangle(app, second, r, g, b);
    }
}

void vyx_gfx_tri(int app_handle, double x1, double y1, double x2, double y2,
                 double x3, double y3, double red, double green, double blue) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    const float r = color_channel(red);
    const float g = color_channel(green);
    const float b = color_channel(blue);
    const double points[3][2] = {{x1, y1}, {x2, y2}, {x3, y3}};
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        const Vertex vertices[3] = {
            d3d_ui_vertex(app, x1, y1, r, g, b),
            d3d_ui_vertex(app, x2, y2, r, g, b),
            d3d_ui_vertex(app, x3, y3, r, g, b),
        };
        flush_instances(app);
        append_ui_vertices(app, vertices, 3);
        return;
    }
#endif
    if (app->backend == kBackendSoftware) soft_fill_triangle(app, points, r, g, b);
}

void vyx_gfx_poll(int app_handle) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    memcpy(app->key_prev, app->key_down, sizeof(app->key_prev));
    app->mouse_delta_x = 0.0;
    app->mouse_delta_y = 0.0;
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        pump_d3d_messages(app);
        return;
    }
#endif
    if (app->backend == kBackendSoftware) sdl_presenter_poll(app);
}

double vyx_gfx_elapsed(int app_handle) {
    GfxApp* app = find_app(app_handle);
    if (!app) return 0.0;
    return monotonic_seconds() - app->start_time;
}

double vyx_gfx_delta_time(int app_handle) {
    GfxApp* app = find_app(app_handle);
    return app ? app->delta_time : 0.0;
}

int vyx_gfx_create_quad_mesh(double width, double height) {
    clear_error();
    if (width <= 0.0 || height <= 0.0) {
        set_error("quad size must be positive");
        return 0;
    }
    const double half_width = width * 0.5;
    const double half_height = height * 0.5;
    MeshBuilder builder;
    memset(&builder, 0, sizeof(builder));
    mesh_vertex(&builder, -half_width, -half_height, 0.0, 0.0, 0.0, -1.0, 0.0, 1.0);
    mesh_vertex(&builder, half_width, -half_height, 0.0, 0.0, 0.0, -1.0, 1.0, 1.0);
    mesh_vertex(&builder, half_width, half_height, 0.0, 0.0, 0.0, -1.0, 1.0, 0.0);
    mesh_vertex(&builder, -half_width, half_height, 0.0, 0.0, 0.0, -1.0, 0.0, 0.0);
    mesh_triangle(&builder, 0, 1, 2);
    mesh_triangle(&builder, 0, 2, 3);
    return mesh_builder_finish(&builder);
}

void vyx_gfx_destroy_mesh(int mesh_handle) {
    if (mesh_handle <= 0 || mesh_handle >= (int)mesh_count) return;
    MeshData* mesh = &meshes[mesh_handle];
    free(mesh->vertices);
    free(mesh->indices);
    memset(mesh, 0, sizeof(*mesh));
    for (int kind = 0; kind < VYX_GFX_SHAPE_COUNT; ++kind) {
        if (shape_mesh_handles[kind] == mesh_handle) shape_mesh_handles[kind] = 0;
    }
#if defined(_WIN32)
    for (size_t i = 1; i < app_count; ++i) {
        GfxApp* app = apps[i];
        if (!app || app->backend != kBackendD3d11) continue;
        for (size_t m = 0; m < app->gpu_mesh_count; ++m) {
            GpuMesh* gpu = &app->gpu_meshes[m];
            if (!gpu->used || gpu->mesh_handle != mesh_handle) continue;
            if (gpu->vertex_buffer) ID3D11Buffer_Release(gpu->vertex_buffer);
            if (gpu->index_buffer) ID3D11Buffer_Release(gpu->index_buffer);
            memset(gpu, 0, sizeof(*gpu));
        }
        if (app->instance_mesh_handle == mesh_handle) {
            app->instance_count = 0;
            app->instance_mesh_handle = 0;
        }
    }
#endif
}

int vyx_gfx_create_unlit_material(double red, double green, double blue) {
    clear_error();
    Material material;
    memset(&material, 0, sizeof(material));
    material.color[0] = color_channel(red);
    material.color[1] = color_channel(green);
    material.color[2] = color_channel(blue);
    material.unlit = 1;
    material.used = 1;
    int handle = push_material(&material);
    if (handle == 0) {
        set_error("out of memory");
        return 0;
    }
    return handle;
}

void vyx_gfx_destroy_material(int material_handle) {
    if (material_handle <= 0 || material_handle >= (int)material_count) return;
    memset(&materials[material_handle], 0, sizeof(Material));
}

void vyx_gfx_set_light_direction(int app_handle, double x, double y, double z) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    app->light_dir[0] = x;
    app->light_dir[1] = y;
    app->light_dir[2] = z;
}

void vyx_gfx_set_light_color(int app_handle, double red, double green, double blue) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    app->light_color[0] = color_channel(red);
    app->light_color[1] = color_channel(green);
    app->light_color[2] = color_channel(blue);
}

int vyx_gfx_key_down(int app_handle, const char* key) {
    GfxApp* app = find_app(app_handle);
    if (!app) return 0;
    const int code = key_from_name(key);
    if (code <= 0) return 0;
    return app->key_down[code] ? 1 : 0;
}

int vyx_gfx_key_pressed(int app_handle, const char* key) {
    GfxApp* app = find_app(app_handle);
    if (!app) return 0;
    const int code = key_from_name(key);
    if (code <= 0) return 0;
    return app->key_down[code] && !app->key_prev[code] ? 1 : 0;
}

double vyx_gfx_mouse_x(int app_handle) {
    GfxApp* app = find_app(app_handle);
    return app ? app->mouse_x : 0.0;
}

double vyx_gfx_mouse_y(int app_handle) {
    GfxApp* app = find_app(app_handle);
    return app ? app->mouse_y : 0.0;
}

double vyx_gfx_mouse_delta_x(int app_handle) {
    GfxApp* app = find_app(app_handle);
    return app ? app->mouse_delta_x : 0.0;
}

double vyx_gfx_mouse_delta_y(int app_handle) {
    GfxApp* app = find_app(app_handle);
    return app ? app->mouse_delta_y : 0.0;
}

int vyx_gfx_map_point(int app_handle, int camera_handle, double x, double y, double z,
                      double* out_x, double* out_y, double* out_depth) {
    GfxApp* app = find_app(app_handle);
    if (!app || camera_handle <= 0 || camera_handle >= (int)camera_count) return 0;
    const Camera* camera = &cameras[camera_handle];
    const Mat4 view = look_at_matrix(camera);
    const double aspect = (double)app->width / (double)app->height;
    const Mat4 projection = perspective_matrix(camera->fov_degrees, aspect, camera->near_plane,
                                               camera->far_plane);
    const Mat4 view_projection = multiply_mat4(&view, &projection);
    float clip_x = 0.0f;
    float clip_y = 0.0f;
    float clip_z = 0.0f;
    float clip_w = 0.0f;
    transform_point(&view_projection, (float)x, (float)y, (float)z, &clip_x, &clip_y, &clip_z,
                    &clip_w);
    if (clip_w <= 1e-6f) return 0;
    const double ndc_x = (double)clip_x / (double)clip_w;
    const double ndc_y = (double)clip_y / (double)clip_w;
    const double ndc_z = (double)clip_z / (double)clip_w;
    if (out_x) *out_x = (ndc_x + 1.0) * 0.5 * (double)app->width;
    if (out_y) *out_y = (1.0 - ndc_y) * 0.5 * (double)app->height;
    if (out_depth) *out_depth = ndc_z;
    return 1;
}
