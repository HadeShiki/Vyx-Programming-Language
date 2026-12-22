#include "gfx.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>

#include <cctype>
#include <cstdio>

namespace vyx::gfx {

namespace {

constexpr double kPi = 3.14159265358979323846;

struct Vertex {
    float values[8];
};

static_assert(sizeof(Vertex) == 32);

struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
};

struct Material {
    float color[3] = {1.0f, 1.0f, 1.0f};
};

struct Camera {
    double fovDegrees = 60.0;
    double nearPlane = 0.1;
    double farPlane = 100.0;
    double eye[3] = {0.0, 0.0, -5.0};
    double target[3] = {0.0, 0.0, 0.0};
};

struct GpuMesh {
    ID3D11Buffer* vertexBuffer = nullptr;
    ID3D11Buffer* indexBuffer = nullptr;
    UINT indexCount = 0;
};

struct GfxApp {
    HWND hwnd = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11DepthStencilState* depthState = nullptr;
    ID3D11RasterizerState* rasterizerState = nullptr;
    ID3D11VertexShader* vertexShader = nullptr;
    ID3D11PixelShader* pixelShader = nullptr;
    ID3D11InputLayout* inputLayout = nullptr;
    ID3D11Buffer* constantBuffer = nullptr;
    std::unordered_map<int, GpuMesh> gpuMeshes;
    int width = 0;
    int height = 0;
    bool open = true;
};

struct Mat4 {
    float m[16]{};
};

struct alignas(16) DrawConstants {
    float worldViewProj[16];
    float materialColor[4];
    float lightDir[4];
    float lightColor[4];
};

const char* const kHlslSource = R"(
cbuffer DrawConstants : register(b0) {
    row_major float4x4 worldViewProj;
    float4 materialColor;
    float4 lightDir;
    float4 lightColor;
};

struct VSInput {
    float3 position : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
};

struct PSInput {
    float4 position : SV_POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
};

PSInput vs_main(VSInput input) {
    PSInput output;
    output.position = mul(float4(input.position, 1.0), worldViewProj);
    output.normal = input.normal;
    output.uv = input.uv;
    return output;
}

float4 ps_main(PSInput input) : SV_TARGET {
    float3 normal = normalize(input.normal);
    float3 toLight = normalize(lightDir.xyz);
    float diffuse = saturate(dot(normal, toLight));
    float3 ambient = materialColor.rgb * 0.18;
    float3 lit = ambient + materialColor.rgb * lightColor.rgb * diffuse;
    return float4(lit, materialColor.a);
}
)";

std::string lastErrorText;
std::vector<std::unique_ptr<GfxApp>> apps(1);
std::vector<MeshData> meshes(1);
std::vector<Material> materials(1);
std::vector<Camera> cameras(1);

void setError(const std::string& message) {
    lastErrorText = message;
}

std::string hresultText(HRESULT hr) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%08lX", static_cast<unsigned long>(hr));
    return buffer;
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    } else if (message == WM_CLOSE) {
        auto* app = reinterpret_cast<GfxApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (app) app->open = false;
        return 0;
    } else if (message == WM_DESTROY) {
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool ensureWindowClass(HINSTANCE instance) {
    constexpr wchar_t kClassName[] = L"VyxGfxD3D11Window";
    static HINSTANCE registered = nullptr;
    if (registered == instance) return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    registered = instance;
    return true;
}

std::wstring toWide(const char* text) {
    if (!text || !*text) return L"Vyx";
    const int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (length <= 1) return L"Vyx";
    std::wstring out(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), length);
    out.resize(static_cast<std::size_t>(length - 1));
    return out;
}

GfxApp* findApp(int handle) {
    if (handle <= 0 || handle >= static_cast<int>(apps.size())) return nullptr;
    return apps[static_cast<std::size_t>(handle)].get();
}

void releaseApp(GfxApp& app) {
    for (auto& entry : app.gpuMeshes) {
        GpuMesh& mesh = entry.second;
        if (mesh.vertexBuffer) mesh.vertexBuffer->Release();
        if (mesh.indexBuffer) mesh.indexBuffer->Release();
    }
    app.gpuMeshes.clear();
    if (app.context) {
        app.context->ClearState();
        app.context->Flush();
    }
    if (app.constantBuffer) { app.constantBuffer->Release(); app.constantBuffer = nullptr; }
    if (app.inputLayout) { app.inputLayout->Release(); app.inputLayout = nullptr; }
    if (app.vertexShader) { app.vertexShader->Release(); app.vertexShader = nullptr; }
    if (app.pixelShader) { app.pixelShader->Release(); app.pixelShader = nullptr; }
    if (app.rasterizerState) { app.rasterizerState->Release(); app.rasterizerState = nullptr; }
    if (app.depthState) { app.depthState->Release(); app.depthState = nullptr; }
    if (app.dsv) { app.dsv->Release(); app.dsv = nullptr; }
    if (app.rtv) { app.rtv->Release(); app.rtv = nullptr; }
    if (app.swapChain) { app.swapChain->Release(); app.swapChain = nullptr; }
    if (app.context) { app.context->Release(); app.context = nullptr; }
    if (app.device) { app.device->Release(); app.device = nullptr; }
    if (app.hwnd && IsWindow(app.hwnd)) DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
}

float colorChannel(double value) {
    return static_cast<float>(std::clamp(value, 0.0, 1.0));
}

bool compileShader(const char* entryPoint, const char* target, ID3DBlob** blob) {
    ID3DBlob* errors = nullptr;
    const HRESULT hr = D3DCompile(kHlslSource, std::strlen(kHlslSource), nullptr, nullptr,
                                  nullptr, entryPoint, target, D3DCOMPILE_ENABLE_STRICTNESS, 0,
                                  blob, &errors);
    if (FAILED(hr)) {
        if (errors) {
            lastErrorText.assign(static_cast<const char*>(errors->GetBufferPointer()),
                                 errors->GetBufferSize());
            errors->Release();
        } else {
            setError("shader compile failed (" + hresultText(hr) + ")");
        }
        return false;
    }
    if (errors) errors->Release();
    return true;
}

bool createRenderResources(GfxApp& app, int width, int height) {
    D3D11_TEXTURE2D_DESC depthDesc{};
    depthDesc.Width = static_cast<UINT>(width);
    depthDesc.Height = static_cast<UINT>(height);
    depthDesc.MipLevels = 1;
    depthDesc.ArraySize = 1;
    depthDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depthDesc.SampleDesc.Count = 1;
    depthDesc.Usage = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ID3D11Texture2D* depthTexture = nullptr;
    HRESULT hr = app.device->CreateTexture2D(&depthDesc, nullptr, &depthTexture);
    if (FAILED(hr)) {
        setError("cannot create depth texture (" + hresultText(hr) + ")");
        return false;
    }
    hr = app.device->CreateDepthStencilView(depthTexture, nullptr, &app.dsv);
    depthTexture->Release();
    if (FAILED(hr)) {
        setError("cannot create depth view (" + hresultText(hr) + ")");
        return false;
    }

    D3D11_DEPTH_STENCIL_DESC depthStateDesc{};
    depthStateDesc.DepthEnable = TRUE;
    depthStateDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    depthStateDesc.DepthFunc = D3D11_COMPARISON_LESS;
    hr = app.device->CreateDepthStencilState(&depthStateDesc, &app.depthState);
    if (FAILED(hr)) {
        setError("cannot create depth state (" + hresultText(hr) + ")");
        return false;
    }

    D3D11_RASTERIZER_DESC rasterizerDesc{};
    rasterizerDesc.FillMode = D3D11_FILL_SOLID;
    rasterizerDesc.CullMode = D3D11_CULL_NONE;
    rasterizerDesc.DepthClipEnable = TRUE;
    hr = app.device->CreateRasterizerState(&rasterizerDesc, &app.rasterizerState);
    if (FAILED(hr)) {
        setError("cannot create rasterizer state (" + hresultText(hr) + ")");
        return false;
    }

    ID3DBlob* vertexBlob = nullptr;
    ID3DBlob* pixelBlob = nullptr;
    if (!compileShader("vs_main", "vs_5_0", &vertexBlob)) return false;
    if (!compileShader("ps_main", "ps_5_0", &pixelBlob)) {
        vertexBlob->Release();
        return false;
    }

    hr = app.device->CreateVertexShader(vertexBlob->GetBufferPointer(), vertexBlob->GetBufferSize(),
                                        nullptr, &app.vertexShader);
    if (FAILED(hr)) {
        vertexBlob->Release();
        pixelBlob->Release();
        setError("cannot create vertex shader (" + hresultText(hr) + ")");
        return false;
    }
    hr = app.device->CreatePixelShader(pixelBlob->GetBufferPointer(), pixelBlob->GetBufferSize(),
                                       nullptr, &app.pixelShader);
    if (FAILED(hr)) {
        vertexBlob->Release();
        pixelBlob->Release();
        setError("cannot create pixel shader (" + hresultText(hr) + ")");
        return false;
    }

    const D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    hr = app.device->CreateInputLayout(layout, 3, vertexBlob->GetBufferPointer(),
                                       vertexBlob->GetBufferSize(), &app.inputLayout);
    vertexBlob->Release();
    pixelBlob->Release();
    if (FAILED(hr)) {
        setError("cannot create input layout (" + hresultText(hr) + ")");
        return false;
    }

    D3D11_BUFFER_DESC constantDesc{};
    constantDesc.ByteWidth = sizeof(DrawConstants);
    constantDesc.Usage = D3D11_USAGE_DYNAMIC;
    constantDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    constantDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = app.device->CreateBuffer(&constantDesc, nullptr, &app.constantBuffer);
    if (FAILED(hr)) {
        setError("cannot create constant buffer (" + hresultText(hr) + ")");
        return false;
    }
    return true;
}

Mat4 multiply(const Mat4& a, const Mat4& b) {
    Mat4 result{};
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a.m[row * 4 + k] * b.m[k * 4 + col];
            }
            result.m[row * 4 + col] = sum;
        }
    }
    return result;
}

Mat4 translationMatrix(double x, double y, double z) {
    Mat4 result{};
    result.m[0] = 1.0f;
    result.m[5] = 1.0f;
    result.m[10] = 1.0f;
    result.m[12] = static_cast<float>(x);
    result.m[13] = static_cast<float>(y);
    result.m[14] = static_cast<float>(z);
    result.m[15] = 1.0f;
    return result;
}

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

Vec3 normalize(Vec3 value) {
    const double length = std::sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
    if (length < 1e-12) return Vec3{0.0, 0.0, 1.0};
    return Vec3{value.x / length, value.y / length, value.z / length};
}

Vec3 cross(Vec3 a, Vec3 b) {
    return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

double dotProduct(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Mat4 lookAtMatrix(const Camera& camera) {
    const Vec3 eye{camera.eye[0], camera.eye[1], camera.eye[2]};
    const Vec3 target{camera.target[0], camera.target[1], camera.target[2]};
    const Vec3 zAxis = normalize(Vec3{target.x - eye.x, target.y - eye.y, target.z - eye.z});
    const Vec3 xAxis = normalize(cross(Vec3{0.0, 1.0, 0.0}, zAxis));
    const Vec3 yAxis = cross(zAxis, xAxis);
    Mat4 result{};
    result.m[0] = static_cast<float>(xAxis.x);
    result.m[1] = static_cast<float>(yAxis.x);
    result.m[2] = static_cast<float>(zAxis.x);
    result.m[4] = static_cast<float>(xAxis.y);
    result.m[5] = static_cast<float>(yAxis.y);
    result.m[6] = static_cast<float>(zAxis.y);
    result.m[8] = static_cast<float>(xAxis.z);
    result.m[9] = static_cast<float>(yAxis.z);
    result.m[10] = static_cast<float>(zAxis.z);
    result.m[12] = static_cast<float>(-dotProduct(xAxis, eye));
    result.m[13] = static_cast<float>(-dotProduct(yAxis, eye));
    result.m[14] = static_cast<float>(-dotProduct(zAxis, eye));
    result.m[15] = 1.0f;
    return result;
}

Mat4 perspectiveMatrix(double fovDegrees, double aspect, double nearPlane, double farPlane) {
    const double scale = 1.0 / std::tan(fovDegrees * 0.5 * kPi / 180.0);
    Mat4 result{};
    result.m[0] = static_cast<float>(scale / aspect);
    result.m[5] = static_cast<float>(scale);
    result.m[10] = static_cast<float>(farPlane / (farPlane - nearPlane));
    result.m[11] = 1.0f;
    result.m[14] = static_cast<float>(-nearPlane * farPlane / (farPlane - nearPlane));
    return result;
}

void appendVertex(std::vector<float>& data, float x, float y, float z,
                  float nx, float ny, float nz, float u, float v) {
    data.push_back(x);
    data.push_back(y);
    data.push_back(z);
    data.push_back(nx);
    data.push_back(ny);
    data.push_back(nz);
    data.push_back(u);
    data.push_back(v);
}

std::vector<float> cubeVertices(float half) {
    std::vector<float> data;
    data.reserve(24 * 8);
    appendVertex(data, -half, -half, -half, 0.0f, 0.0f, -1.0f, 0.0f, 1.0f);
    appendVertex(data, -half, half, -half, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f);
    appendVertex(data, half, half, -half, 0.0f, 0.0f, -1.0f, 1.0f, 0.0f);
    appendVertex(data, half, -half, -half, 0.0f, 0.0f, -1.0f, 1.0f, 1.0f);

    appendVertex(data, half, -half, half, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f);
    appendVertex(data, half, half, half, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    appendVertex(data, -half, half, half, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f);
    appendVertex(data, -half, -half, half, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);

    appendVertex(data, -half, -half, half, -1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
    appendVertex(data, -half, half, half, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    appendVertex(data, -half, half, -half, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f);
    appendVertex(data, -half, -half, -half, -1.0f, 0.0f, 0.0f, 1.0f, 1.0f);

    appendVertex(data, half, -half, -half, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
    appendVertex(data, half, half, -half, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    appendVertex(data, half, half, half, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f);
    appendVertex(data, half, -half, half, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f);

    appendVertex(data, -half, half, -half, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f);
    appendVertex(data, -half, half, half, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    appendVertex(data, half, half, half, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f);
    appendVertex(data, half, half, -half, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f);

    appendVertex(data, -half, -half, half, 0.0f, -1.0f, 0.0f, 0.0f, 1.0f);
    appendVertex(data, -half, -half, -half, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f);
    appendVertex(data, half, -half, -half, 0.0f, -1.0f, 0.0f, 1.0f, 0.0f);
    appendVertex(data, half, -half, half, 0.0f, -1.0f, 0.0f, 1.0f, 1.0f);
    return data;
}

std::vector<std::uint32_t> cubeIndices() {
    std::vector<std::uint32_t> indices;
    indices.reserve(36);
    for (std::uint32_t face = 0; face < 6; ++face) {
        const std::uint32_t base = face * 4;
        indices.push_back(base);
        indices.push_back(base + 1);
        indices.push_back(base + 2);
        indices.push_back(base);
        indices.push_back(base + 2);
        indices.push_back(base + 3);
    }
    return indices;
}

GpuMesh* ensureGpuMesh(GfxApp& app, int meshHandle) {
    auto found = app.gpuMeshes.find(meshHandle);
    if (found != app.gpuMeshes.end()) return &found->second;
    const MeshData& data = meshes[static_cast<std::size_t>(meshHandle)];
    GpuMesh gpu{};

    D3D11_BUFFER_DESC vertexDesc{};
    vertexDesc.ByteWidth = static_cast<UINT>(data.vertices.size() * sizeof(Vertex));
    vertexDesc.Usage = D3D11_USAGE_IMMUTABLE;
    vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertexData{};
    vertexData.pSysMem = data.vertices.data();
    HRESULT hr = app.device->CreateBuffer(&vertexDesc, &vertexData, &gpu.vertexBuffer);
    if (FAILED(hr)) {
        setError("cannot create vertex buffer (" + hresultText(hr) + ")");
        return nullptr;
    }

    D3D11_BUFFER_DESC indexDesc{};
    indexDesc.ByteWidth = static_cast<UINT>(data.indices.size() * sizeof(std::uint32_t));
    indexDesc.Usage = D3D11_USAGE_IMMUTABLE;
    indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA indexData{};
    indexData.pSysMem = data.indices.data();
    hr = app.device->CreateBuffer(&indexDesc, &indexData, &gpu.indexBuffer);
    if (FAILED(hr)) {
        gpu.vertexBuffer->Release();
        setError("cannot create index buffer (" + hresultText(hr) + ")");
        return nullptr;
    }
    gpu.indexCount = static_cast<UINT>(data.indices.size());
    auto inserted = app.gpuMeshes.emplace(meshHandle, gpu);
    return &inserted.first->second;
}

}

int create(int width, int height, const char* title, const char* backend) {
    lastErrorText.clear();
    if (width <= 0 || height <= 0) {
        setError("window size must be positive");
        return 0;
    }
    std::string backendName = backend ? backend : "auto";
    std::transform(backendName.begin(), backendName.end(), backendName.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (backendName != "auto" && backendName != "d3d11") {
        setError("unsupported graphics backend '" + backendName + "'");
        return 0;
    }

    HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!ensureWindowClass(instance)) {
        setError("cannot register window class");
        return 0;
    }

    auto app = std::make_unique<GfxApp>();
    app->width = width;
    app->height = height;

    RECT rect{0, 0, width, height};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    const std::wstring wideTitle = toWide(title);
    app->hwnd = CreateWindowExW(0, L"VyxGfxD3D11Window", wideTitle.c_str(), WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT,
                                rect.right - rect.left, rect.bottom - rect.top,
                                nullptr, nullptr, instance, app.get());
    if (!app->hwnd) {
        setError("cannot create window");
        return 0;
    }
    ShowWindow(app->hwnd, SW_SHOW);
    UpdateWindow(app->hwnd);

    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferCount = 2;
    desc.BufferDesc.Width = static_cast<UINT>(width);
    desc.BufferDesc.Height = static_cast<UINT>(height);
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.OutputWindow = app->hwnd;
    desc.SampleDesc.Count = 1;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL featureLevel{};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
        &desc, &app->swapChain, &app->device, &featureLevel, &app->context);
    if (FAILED(hr)) {
        app->swapChain = nullptr;
        app->device = nullptr;
        app->context = nullptr;
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
            &desc, &app->swapChain, &app->device, &featureLevel, &app->context);
    }
    if (FAILED(hr)) {
        setError("cannot create D3D11 device (" + hresultText(hr) + ")");
        releaseApp(*app);
        return 0;
    }

    ID3D11Texture2D* backBuffer = nullptr;
    hr = app->swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer));
    if (FAILED(hr) || !backBuffer) {
        setError("cannot get swap chain buffer (" + hresultText(hr) + ")");
        releaseApp(*app);
        return 0;
    }
    hr = app->device->CreateRenderTargetView(backBuffer, nullptr, &app->rtv);
    backBuffer->Release();
    if (FAILED(hr)) {
        setError("cannot create render target view (" + hresultText(hr) + ")");
        releaseApp(*app);
        return 0;
    }

    if (!createRenderResources(*app, width, height)) {
        releaseApp(*app);
        return 0;
    }

    const int handle = static_cast<int>(apps.size());
    apps.push_back(std::move(app));
    return handle;
}

void beginFrame(int appHandle) {
    GfxApp* app = findApp(appHandle);
    if (!app) return;
    MSG message{};
    while (PeekMessageW(&message, app->hwnd, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (!app->context || !app->rtv) return;
    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(app->width);
    viewport.Height = static_cast<float>(app->height);
    viewport.MaxDepth = 1.0f;
    app->context->RSSetViewports(1, &viewport);
    app->context->OMSetRenderTargets(1, &app->rtv, app->dsv);
    if (app->depthState) app->context->OMSetDepthStencilState(app->depthState, 0);
    if (app->rasterizerState) app->context->RSSetState(app->rasterizerState);
    if (app->dsv) app->context->ClearDepthStencilView(app->dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
}

void clear(int appHandle, double red, double green, double blue, double alpha) {
    GfxApp* app = findApp(appHandle);
    if (!app || !app->context || !app->rtv) return;
    const float color[4] = {
        colorChannel(red), colorChannel(green), colorChannel(blue), colorChannel(alpha),
    };
    app->context->ClearRenderTargetView(app->rtv, color);
}

void endFrame(int appHandle) {
    GfxApp* app = findApp(appHandle);
    if (!app || !app->swapChain) return;
    const HRESULT hr = app->swapChain->Present(1, 0);
    if (FAILED(hr)) setError("cannot present frame (" + hresultText(hr) + ")");
}

bool shouldClose(int appHandle) {
    GfxApp* app = findApp(appHandle);
    if (!app) return true;
    return !app->open;
}

void destroy(int appHandle) {
    if (appHandle <= 0 || appHandle >= static_cast<int>(apps.size())) return;
    if (apps[static_cast<std::size_t>(appHandle)]) releaseApp(*apps[static_cast<std::size_t>(appHandle)]);
    apps[static_cast<std::size_t>(appHandle)].reset();
}

void shutdown() {
    for (std::size_t i = 1; i < apps.size(); ++i) {
        if (apps[i]) releaseApp(*apps[i]);
    }
    apps.resize(1);
    meshes.clear();
    meshes.emplace_back();
    materials.clear();
    materials.emplace_back();
    cameras.clear();
    cameras.emplace_back();
    lastErrorText.clear();
}

const char* lastError() {
    return lastErrorText.c_str();
}

int createCamera(double fovDegrees, double nearPlane, double farPlane) {
    lastErrorText.clear();
    if (fovDegrees <= 1.0 || fovDegrees >= 179.0) {
        setError("camera field of view must be between 1 and 179 degrees");
        return 0;
    }
    if (nearPlane <= 0.0 || farPlane <= nearPlane) {
        setError("camera near plane must be positive and smaller than the far plane");
        return 0;
    }
    Camera camera;
    camera.fovDegrees = fovDegrees;
    camera.nearPlane = nearPlane;
    camera.farPlane = farPlane;
    const int handle = static_cast<int>(cameras.size());
    cameras.push_back(camera);
    return handle;
}

void cameraLookAt(int cameraHandle, double eyeX, double eyeY, double eyeZ,
                  double targetX, double targetY, double targetZ) {
    if (cameraHandle <= 0 || cameraHandle >= static_cast<int>(cameras.size())) return;
    Camera& camera = cameras[static_cast<std::size_t>(cameraHandle)];
    camera.eye[0] = eyeX;
    camera.eye[1] = eyeY;
    camera.eye[2] = eyeZ;
    camera.target[0] = targetX;
    camera.target[1] = targetY;
    camera.target[2] = targetZ;
}

int createMesh(const float* vertices, int vertexCount, const std::uint32_t* indices, int indexCount) {
    lastErrorText.clear();
    if (!vertices || !indices || vertexCount <= 0 || indexCount < 3 || indexCount % 3 != 0) {
        setError("mesh needs vertices and triangle indices");
        return 0;
    }
    for (int i = 0; i < indexCount; ++i) {
        if (indices[i] >= static_cast<std::uint32_t>(vertexCount)) {
            setError("mesh index is out of range");
            return 0;
        }
    }
    MeshData mesh;
    mesh.vertices.resize(static_cast<std::size_t>(vertexCount));
    std::memcpy(mesh.vertices.data(), vertices,
                static_cast<std::size_t>(vertexCount) * 8 * sizeof(float));
    mesh.indices.assign(indices, indices + indexCount);
    const int handle = static_cast<int>(meshes.size());
    meshes.push_back(std::move(mesh));
    return handle;
}

int createCubeMesh(double size) {
    lastErrorText.clear();
    if (size <= 0.0) {
        setError("cube size must be positive");
        return 0;
    }
    const std::vector<float> vertices = cubeVertices(static_cast<float>(size) * 0.5f);
    const std::vector<std::uint32_t> indices = cubeIndices();
    return createMesh(vertices.data(), static_cast<int>(vertices.size() / 8),
                      indices.data(), static_cast<int>(indices.size()));
}

int createLitMaterial(double red, double green, double blue) {
    lastErrorText.clear();
    Material material;
    material.color[0] = colorChannel(red);
    material.color[1] = colorChannel(green);
    material.color[2] = colorChannel(blue);
    const int handle = static_cast<int>(materials.size());
    materials.push_back(material);
    return handle;
}

void draw(int appHandle, int cameraHandle, int meshHandle, int materialHandle,
          double x, double y, double z) {
    GfxApp* app = findApp(appHandle);
    if (!app || !app->context || !app->inputLayout || !app->vertexShader ||
        !app->pixelShader || !app->constantBuffer) {
        return;
    }
    if (cameraHandle <= 0 || cameraHandle >= static_cast<int>(cameras.size())) return;
    if (meshHandle <= 0 || meshHandle >= static_cast<int>(meshes.size())) return;
    if (materialHandle <= 0 || materialHandle >= static_cast<int>(materials.size())) return;

    GpuMesh* gpuMesh = ensureGpuMesh(*app, meshHandle);
    if (!gpuMesh) return;

    const Camera& camera = cameras[static_cast<std::size_t>(cameraHandle)];
    const Material& material = materials[static_cast<std::size_t>(materialHandle)];
    const Mat4 world = translationMatrix(x, y, z);
    const Mat4 view = lookAtMatrix(camera);
    const double aspect = static_cast<double>(app->width) / static_cast<double>(app->height);
    const Mat4 projection = perspectiveMatrix(camera.fovDegrees, aspect,
                                              camera.nearPlane, camera.farPlane);
    const Mat4 worldViewProjection = multiply(multiply(world, view), projection);

    DrawConstants constants{};
    std::memcpy(constants.worldViewProj, worldViewProjection.m, sizeof(constants.worldViewProj));
    constants.materialColor[0] = material.color[0];
    constants.materialColor[1] = material.color[1];
    constants.materialColor[2] = material.color[2];
    constants.materialColor[3] = 1.0f;
    constants.lightDir[0] = 0.5f;
    constants.lightDir[1] = 0.9f;
    constants.lightDir[2] = -0.6f;
    constants.lightDir[3] = 0.0f;
    constants.lightColor[0] = 1.0f;
    constants.lightColor[1] = 0.96f;
    constants.lightColor[2] = 0.9f;
    constants.lightColor[3] = 1.0f;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    HRESULT hr = app->context->Map(app->constantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) {
        setError("cannot map constant buffer (" + hresultText(hr) + ")");
        return;
    }
    std::memcpy(mapped.pData, &constants, sizeof(constants));
    app->context->Unmap(app->constantBuffer, 0);

    app->context->IASetInputLayout(app->inputLayout);
    app->context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(Vertex);
    const UINT offset = 0;
    app->context->IASetVertexBuffers(0, 1, &gpuMesh->vertexBuffer, &stride, &offset);
    app->context->IASetIndexBuffer(gpuMesh->indexBuffer, DXGI_FORMAT_R32_UINT, 0);
    app->context->VSSetShader(app->vertexShader, nullptr, 0);
    app->context->PSSetShader(app->pixelShader, nullptr, 0);
    app->context->VSSetConstantBuffers(0, 1, &app->constantBuffer);
    app->context->PSSetConstantBuffers(0, 1, &app->constantBuffer);
    app->context->DrawIndexed(gpuMesh->indexCount, 0, 0);
}

}

#else

namespace vyx::gfx {

namespace {

std::string lastErrorText = "gfx backend requires Windows";

}

int create(int, int, const char*, const char*) { return 0; }
void beginFrame(int) {}
void clear(int, double, double, double, double) {}
void endFrame(int) {}
bool shouldClose(int) { return true; }
void destroy(int) {}
void shutdown() {}
const char* lastError() { return lastErrorText.c_str(); }
int createCamera(double, double, double) { return 0; }
void cameraLookAt(int, double, double, double, double, double, double) {}
int createMesh(const float*, int, const std::uint32_t*, int) { return 0; }
int createCubeMesh(double) { return 0; }
int createLitMaterial(double, double, double) { return 0; }
void draw(int, int, int, int, double, double, double) {}

}

#endif
