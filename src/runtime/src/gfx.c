#include "gfx.h"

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
#include <ctype.h>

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
} Material;

typedef struct Camera {
    double fov_degrees;
    double near_plane;
    double far_plane;
    double eye[3];
    double target[3];
} Camera;

typedef struct GpuMesh {
    ID3D11Buffer* vertex_buffer;
    ID3D11Buffer* index_buffer;
    UINT index_count;
    int mesh_handle;
    int used;
} GpuMesh;

typedef struct GfxApp {
    HWND hwnd;
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    IDXGISwapChain* swap_chain;
    ID3D11RenderTargetView* rtv;
    ID3D11DepthStencilView* dsv;
    ID3D11DepthStencilState* depth_state;
    ID3D11RasterizerState* rasterizer_state;
    ID3D11VertexShader* vertex_shader;
    ID3D11PixelShader* pixel_shader;
    ID3D11InputLayout* input_layout;
    ID3D11Buffer* constant_buffer;
    GpuMesh* gpu_meshes;
    size_t gpu_mesh_count;
    size_t gpu_mesh_capacity;
    int width;
    int height;
    int open;
} GfxApp;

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

static const double kPi = 3.14159265358979323846;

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
    "}\n";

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

static void set_error_hr(const char* prefix, HRESULT hr) {
    char code[32];
    snprintf(code, sizeof(code), "0x%08lX", (unsigned long)hr);
    set_error_text(prefix, code);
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

static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        CREATESTRUCTW* create = (CREATESTRUCTW*)lParam;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)create->lpCreateParams);
    } else if (message == WM_CLOSE) {
        GfxApp* app = (GfxApp*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
        if (app) app->open = 0;
        return 0;
    } else if (message == WM_DESTROY) {
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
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

static GfxApp* find_app(int handle) {
    if (handle <= 0 || handle >= (int)app_count) return NULL;
    return apps[handle];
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

static void release_app(GfxApp* app) {
    release_gpu_meshes(app);
    if (app->context) {
        ID3D11DeviceContext_ClearState(app->context);
        ID3D11DeviceContext_Flush(app->context);
    }
    if (app->constant_buffer) { ID3D11Buffer_Release(app->constant_buffer); app->constant_buffer = NULL; }
    if (app->input_layout) { ID3D11InputLayout_Release(app->input_layout); app->input_layout = NULL; }
    if (app->vertex_shader) { ID3D11VertexShader_Release(app->vertex_shader); app->vertex_shader = NULL; }
    if (app->pixel_shader) { ID3D11PixelShader_Release(app->pixel_shader); app->pixel_shader = NULL; }
    if (app->rasterizer_state) { ID3D11RasterizerState_Release(app->rasterizer_state); app->rasterizer_state = NULL; }
    if (app->depth_state) { ID3D11DepthStencilState_Release(app->depth_state); app->depth_state = NULL; }
    if (app->dsv) { ID3D11DepthStencilView_Release(app->dsv); app->dsv = NULL; }
    if (app->rtv) { ID3D11RenderTargetView_Release(app->rtv); app->rtv = NULL; }
    if (app->swap_chain) { IDXGISwapChain_Release(app->swap_chain); app->swap_chain = NULL; }
    if (app->context) { ID3D11DeviceContext_Release(app->context); app->context = NULL; }
    if (app->device) { ID3D11Device_Release(app->device); app->device = NULL; }
    if (app->hwnd && IsWindow(app->hwnd)) DestroyWindow(app->hwnd);
    app->hwnd = NULL;
}

static float color_channel(double value) {
    if (value < 0.0) value = 0.0;
    if (value > 1.0) value = 1.0;
    return (float)value;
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
    return 1;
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

static Mat4 translation_matrix(double x, double y, double z) {
    Mat4 result;
    memset(&result, 0, sizeof(result));
    result.m[0] = 1.0f;
    result.m[5] = 1.0f;
    result.m[10] = 1.0f;
    result.m[12] = (float)x;
    result.m[13] = (float)y;
    result.m[14] = (float)z;
    result.m[15] = 1.0f;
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
    Vec3 x_axis = normalize_vec3(cross_vec3(up, z_axis));
    Vec3 y_axis = cross_vec3(z_axis, x_axis);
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
    if (strcmp(backend_name, "auto") != 0 && strcmp(backend_name, "d3d11") != 0) {
        set_error_text("unsupported graphics backend '", backend_name);
        char* joined = (char*)malloc(strlen(last_error_text ? last_error_text : "") + 2);
        if (joined) {
            sprintf(joined, "%s'", last_error_text ? last_error_text : "");
            set_error(joined);
            free(joined);
        }
        return 0;
    }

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
    app->width = width;
    app->height = height;
    app->open = 1;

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
        release_app(app);
        free(app);
        return 0;
    }

    ID3D11Texture2D* back_buffer = NULL;
    hr = IDXGISwapChain_GetBuffer(app->swap_chain, 0, &IID_ID3D11Texture2D,
                                  (void**)&back_buffer);
    if (FAILED(hr) || !back_buffer) {
        set_error_hr("cannot get swap chain buffer (", hr);
        release_app(app);
        free(app);
        return 0;
    }
    hr = ID3D11Device_CreateRenderTargetView(app->device, (ID3D11Resource*)back_buffer, NULL,
                                             &app->rtv);
    ID3D11Texture2D_Release(back_buffer);
    if (FAILED(hr)) {
        set_error_hr("cannot create render target view (", hr);
        release_app(app);
        free(app);
        return 0;
    }

    if (!create_render_resources(app, width, height)) {
        release_app(app);
        free(app);
        return 0;
    }

    int handle = push_app(app);
    if (handle == 0) {
        set_error("out of memory");
        release_app(app);
        free(app);
        return 0;
    }
    return handle;
}

void vyx_gfx_begin_frame(int app_handle) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    MSG message;
    while (PeekMessageW(&message, app->hwnd, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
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
        ID3D11DeviceContext_ClearDepthStencilView(app->context, app->dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
    }
}

void vyx_gfx_clear(int app_handle, double red, double green, double blue, double alpha) {
    GfxApp* app = find_app(app_handle);
    if (!app || !app->context || !app->rtv) return;
    const float color[4] = {
        color_channel(red), color_channel(green), color_channel(blue), color_channel(alpha),
    };
    ID3D11DeviceContext_ClearRenderTargetView(app->context, app->rtv, color);
}

void vyx_gfx_end_frame(int app_handle) {
    GfxApp* app = find_app(app_handle);
    if (!app || !app->swap_chain) return;
    const HRESULT hr = IDXGISwapChain_Present(app->swap_chain, 1, 0);
    if (FAILED(hr)) set_error_hr("cannot present frame (", hr);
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
    material.color[0] = color_channel(red);
    material.color[1] = color_channel(green);
    material.color[2] = color_channel(blue);
    int handle = push_material(&material);
    if (handle == 0) {
        set_error("out of memory");
        return 0;
    }
    return handle;
}

void vyx_gfx_draw(int app_handle, int camera_handle, int mesh_handle, int material_handle,
                  double x, double y, double z) {
    GfxApp* app = find_app(app_handle);
    if (!app || !app->context || !app->input_layout || !app->vertex_shader ||
        !app->pixel_shader || !app->constant_buffer) {
        return;
    }
    if (camera_handle <= 0 || camera_handle >= (int)camera_count) return;
    if (mesh_handle <= 0 || mesh_handle >= (int)mesh_count) return;
    if (material_handle <= 0 || material_handle >= (int)material_count) return;

    GpuMesh* gpu_mesh = ensure_gpu_mesh(app, mesh_handle);
    if (!gpu_mesh) return;

    const Camera* camera = &cameras[camera_handle];
    const Material* material = &materials[material_handle];
    const Mat4 world = translation_matrix(x, y, z);
    const Mat4 view = look_at_matrix(camera);
    const double aspect = (double)app->width / (double)app->height;
    const Mat4 projection = perspective_matrix(camera->fov_degrees, aspect, camera->near_plane,
                                               camera->far_plane);
    const Mat4 world_view = multiply_mat4(&world, &view);
    const Mat4 world_view_projection = multiply_mat4(&world_view, &projection);

    DrawConstants constants;
    memset(&constants, 0, sizeof(constants));
    memcpy(constants.world_view_proj, world_view_projection.m,
           sizeof(constants.world_view_proj));
    constants.material_color[0] = material->color[0];
    constants.material_color[1] = material->color[1];
    constants.material_color[2] = material->color[2];
    constants.material_color[3] = 1.0f;
    constants.light_dir[0] = 0.5f;
    constants.light_dir[1] = 0.9f;
    constants.light_dir[2] = -0.6f;
    constants.light_dir[3] = 0.0f;
    constants.light_color[0] = 1.0f;
    constants.light_color[1] = 0.96f;
    constants.light_color[2] = 0.9f;
    constants.light_color[3] = 1.0f;

    D3D11_MAPPED_SUBRESOURCE mapped;
    memset(&mapped, 0, sizeof(mapped));
    HRESULT hr = ID3D11DeviceContext_Map(app->context, (ID3D11Resource*)app->constant_buffer, 0,
                                         D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) {
        set_error_hr("cannot map constant buffer (", hr);
        return;
    }
    memcpy(mapped.pData, &constants, sizeof(constants));
    ID3D11DeviceContext_Unmap(app->context, (ID3D11Resource*)app->constant_buffer, 0);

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
    ID3D11DeviceContext_PSSetShader(app->context, app->pixel_shader, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(app->context, 0, 1, &app->constant_buffer);
    ID3D11DeviceContext_PSSetConstantBuffers(app->context, 0, 1, &app->constant_buffer);
    ID3D11DeviceContext_DrawIndexed(app->context, gpu_mesh->index_count, 0, 0);
}

#else

int vyx_gfx_create(int width, int height, const char* title, const char* backend) {
    (void)width;
    (void)height;
    (void)title;
    (void)backend;
    return 0;
}
void vyx_gfx_begin_frame(int app) { (void)app; }
void vyx_gfx_clear(int app, double red, double green, double blue, double alpha) {
    (void)app;
    (void)red;
    (void)green;
    (void)blue;
    (void)alpha;
}
void vyx_gfx_end_frame(int app) { (void)app; }
int vyx_gfx_should_close(int app) {
    (void)app;
    return 1;
}
void vyx_gfx_destroy(int app) { (void)app; }
void vyx_gfx_shutdown(void) {}
const char* vyx_gfx_last_error(void) { return "gfx backend requires Windows"; }
int vyx_gfx_create_camera(double fov_degrees, double near_plane, double far_plane) {
    (void)fov_degrees;
    (void)near_plane;
    (void)far_plane;
    return 0;
}
void vyx_gfx_camera_look_at(int camera_handle, double eye_x, double eye_y, double eye_z,
                            double target_x, double target_y, double target_z) {
    (void)camera_handle;
    (void)eye_x;
    (void)eye_y;
    (void)eye_z;
    (void)target_x;
    (void)target_y;
    (void)target_z;
}
int vyx_gfx_create_mesh(const float* vertices, int vertex_count, const uint32_t* indices,
                        int index_count) {
    (void)vertices;
    (void)vertex_count;
    (void)indices;
    (void)index_count;
    return 0;
}
int vyx_gfx_create_cube_mesh(double size) {
    (void)size;
    return 0;
}
int vyx_gfx_create_lit_material(double red, double green, double blue) {
    (void)red;
    (void)green;
    (void)blue;
    return 0;
}
void vyx_gfx_draw(int app_handle, int camera_handle, int mesh_handle, int material_handle,
                  double x, double y, double z) {
    (void)app_handle;
    (void)camera_handle;
    (void)mesh_handle;
    (void)material_handle;
    (void)x;
    (void)y;
    (void)z;
}

#endif
