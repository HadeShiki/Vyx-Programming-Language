#include "../gfx_internal.h"
#include "../gfx_backend.h"

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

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

#if defined(_WIN32)
void set_error_hr(const char* prefix, HRESULT hr) {
    char code[32];
    snprintf(code, sizeof(code), "0x%08lX", (unsigned long)hr);
    set_error_text(prefix, code);
}

int key_from_vk(WPARAM vk) {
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

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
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

void pump_d3d_messages(GfxApp* app) {
    if (!app) return;
    MSG message;
    while (PeekMessageW(&message, app->hwnd, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

int ensure_window_class(HINSTANCE instance) {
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

wchar_t* to_wide(const char* text) {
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

void release_gpu_meshes(GfxApp* app) {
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

void release_d3d(GfxApp* app) {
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

int compile_shader(const char* entry_point, const char* target, ID3DBlob** blob) {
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

int create_render_resources(GfxApp* app, int width, int height) {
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

GpuMesh* ensure_gpu_mesh(GfxApp* app, int mesh_handle) {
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

int upload_constants(GfxApp* app, const DrawConstants* constants) {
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

void flush_ui_batch(GfxApp* app) {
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

Vertex d3d_ui_vertex(GfxApp* app, double x, double y, float red, float green, float blue) {
    Vertex vertex;
    memset(&vertex, 0, sizeof(vertex));
    vertex.values[0] = (float)(x / (double)app->width * 2.0 - 1.0);
    vertex.values[1] = (float)(1.0 - y / (double)app->height * 2.0);
    vertex.values[3] = red;
    vertex.values[4] = green;
    vertex.values[5] = blue;
    return vertex;
}

void append_ui_vertices(GfxApp* app, const Vertex* vertices, size_t count) {
    if (!app->ui_batch || count > (size_t)kUiBatchCapacity) return;
    if (app->ui_batch_count + count > (size_t)kUiBatchCapacity) flush_ui_batch(app);
    memcpy(app->ui_batch + app->ui_batch_count, vertices, count * sizeof(Vertex));
    app->ui_batch_count += count;
}

void flush_instances(GfxApp* app) {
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

void append_instance(GfxApp* app, int camera_handle, int mesh_handle,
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

void draw_d3d_gpu_mesh(GfxApp* app, const Camera* camera, GpuMesh* gpu_mesh,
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

#if defined(_WIN32)
void d3d_begin_frame(GfxApp* app) {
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
    if (app->depth_state) ID3D11DeviceContext_OMSetDepthStencilState(app->context, app->depth_state, 0);
    if (app->rasterizer_state) ID3D11DeviceContext_RSSetState(app->context, app->rasterizer_state);
    if (app->dsv) ID3D11DeviceContext_ClearDepthStencilView(app->context, app->dsv, D3D11_CLEAR_DEPTH,
                                                             1.0f, 0);
}

void d3d_clear(GfxApp* app, double red, double green, double blue, double alpha) {
    flush_ui_batch(app);
    flush_instances(app);
    if (!app->context || !app->rtv) return;
    const float color[4] = {
        color_channel(red), color_channel(green), color_channel(blue), color_channel(alpha),
    };
    ID3D11DeviceContext_ClearRenderTargetView(app->context, app->rtv, color);
}

void d3d_end_frame(GfxApp* app) {
    flush_ui_batch(app);
    flush_instances(app);
    if (!app->swap_chain) return;
    const HRESULT hr = IDXGISwapChain_Present(app->swap_chain, 1, 0);
    if (FAILED(hr)) set_error_hr("cannot present frame (", hr);
}

const GfxBackend gfx_d3d11_backend_ops = {
    "d3d11",
    create_d3d_app,
    release_d3d,
    d3d_begin_frame,
    d3d_clear,
    d3d_end_frame,
};

const GfxBackend* gfx_d3d11_backend(void) { return &gfx_d3d11_backend_ops; }
#endif

int create_d3d_app(int width, int height, const char* title) {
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
#if defined(_WIN32)
    app->ops = gfx_d3d11_backend();
#endif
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

#endif