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

#include "gfx_types.h"
#include "gfx_backend.h"
#include "gfx_internal.h"



char* last_error_text = NULL;
GfxApp** apps = NULL;
size_t app_count = 1;
size_t app_capacity = 0;
MeshData* meshes = NULL;
size_t mesh_count = 1;
size_t mesh_capacity = 0;
Material* materials = NULL;
size_t material_count = 1;
size_t material_capacity = 0;
Camera* cameras = NULL;
size_t camera_count = 1;
size_t camera_capacity = 0;
int shape_mesh_handles[VYX_GFX_SHAPE_COUNT] = {0};

void set_error(const char* message) {
    const char* text = message ? message : "";
    size_t length = strlen(text);
    char* copy = (char*)realloc(last_error_text, length + 1);
    if (!copy) return;
    memcpy(copy, text, length + 1);
    last_error_text = copy;
}

void clear_error(void) {
    if (!last_error_text) {
        last_error_text = (char*)calloc(1, 1);
        return;
    }
    last_error_text[0] = '\0';
}

void set_error_text(const char* prefix, const char* detail) {
    size_t prefix_length = strlen(prefix);
    size_t detail_length = strlen(detail);
    char* text = (char*)malloc(prefix_length + detail_length + 1);
    if (!text) return;
    memcpy(text, prefix, prefix_length);
    memcpy(text + prefix_length, detail, detail_length + 1);
    set_error(text);
    free(text);
}

int reserve_array(void*** array, size_t* capacity, size_t needed) {
    if (needed <= *capacity) return 1;
    size_t next = *capacity ? *capacity * 2 : 8;
    while (next < needed) next *= 2;
    void** grown = (void**)realloc(*array, next * sizeof(void*));
    if (!grown) return 0;
    *array = grown;
    *capacity = next;
    return 1;
}

int push_app(GfxApp* app) {
    size_t index = app_count;
    if (!reserve_array((void***)&apps, &app_capacity, index + 1)) return 0;
    apps[index] = app;
    app_count = index + 1;
    return (int)index;
}

int push_mesh(const MeshData* mesh) {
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

int push_material(const Material* material) {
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

int push_camera(const Camera* camera) {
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

GfxApp* find_app(int handle) {
    if (handle <= 0 || handle >= (int)app_count) return NULL;
    return apps[handle];
}

double monotonic_seconds(void) {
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

void update_mouse(GfxApp* app, double x, double y) {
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

void init_app_state(GfxApp* app) {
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

int key_from_name(const char* key) {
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

int key_from_sdl(int32_t symbol) {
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

float color_channel(double value) {
    if (value < 0.0) value = 0.0;
    if (value > 1.0) value = 1.0;
    return (float)value;
}

Mat4 multiply_mat4(const Mat4* a, const Mat4* b) {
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

Mat4 scale_translation_matrix(double x, double y, double z, double sx, double sy,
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

Mat4 translation_matrix(double x, double y, double z) {
    return scale_translation_matrix(x, y, z, 1.0, 1.0, 1.0);
}

Mat4 scale_matrix(double sx, double sy, double sz) {
    return scale_translation_matrix(0.0, 0.0, 0.0, sx, sy, sz);
}

Mat4 rotation_x_matrix(double degrees) {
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

Mat4 rotation_y_matrix(double degrees) {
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

Mat4 rotation_z_matrix(double degrees) {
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

Mat4 shape_matrix(const VyxGfxShape* shape) {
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

Vec3 normalize_vec3(Vec3 value) {
    const double length = sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
    if (length < 1e-12) {
        Vec3 fallback = {0.0, 0.0, 1.0};
        return fallback;
    }
    Vec3 result = {value.x / length, value.y / length, value.z / length};
    return result;
}

Vec3 cross_vec3(Vec3 a, Vec3 b) {
    Vec3 result = {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    return result;
}

double dot_vec3(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Mat4 look_at_matrix(const Camera* camera) {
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

Mat4 perspective_matrix(double fov_degrees, double aspect, double near_plane,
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

void append_vertex(float* data, size_t* count, float x, float y, float z, float nx,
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

void fill_cube_vertices(float* data, float half, size_t* count) {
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

void fill_cube_indices(uint32_t* data) {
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

uint32_t mesh_vertex(MeshBuilder* builder, double x, double y, double z, double nx,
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

void mesh_triangle(MeshBuilder* builder, uint32_t a, uint32_t b, uint32_t c) {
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

int mesh_builder_finish(MeshBuilder* builder) {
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

int make_plane_mesh(void) {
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

int make_cube_mesh(void) {
    float vertices[24 * 8];
    uint32_t indices[36];
    size_t vertex_rows = 0;
    fill_cube_vertices(vertices, 0.5f, &vertex_rows);
    fill_cube_indices(indices);
    return vyx_gfx_create_mesh(vertices, (int)vertex_rows, indices, 36);
}

int make_sphere_mesh(void) {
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

int make_cylinder_mesh(void) {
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

int make_cone_mesh(void) {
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

int make_torus_mesh(void) {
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

int builtin_mesh_handle(int kind) {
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




















#define VYX_SDL_BIND(api, field, symbol_name) \
    sdl_bind_symbol((api)->library, symbol_name, &(api)->field, sizeof((api)->field))


#undef VYX_SDL_BIND






void release_app(GfxApp* app) {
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
    const int want_vulkan = strcmp(backend_name, "vulkan") == 0;
    if (!automatic && !want_d3d11 && !want_software && !want_vulkan) {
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
    if (want_vulkan || automatic) {
        int handle = create_vulkan_app(width, height, title);
        if (handle != 0) return handle;
        if (want_vulkan) return 0;
        clear_error();
    }
    return create_software_app(width, height, title);
}

void vyx_gfx_begin_frame(int app_handle) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    const double now = monotonic_seconds();
    app->delta_time = now - app->last_frame_time;
    app->last_frame_time = now;
    if (app->ops && app->ops->begin_frame) { app->ops->begin_frame(app); return; }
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
    if (app->ops && app->ops->clear) { app->ops->clear(app, red, green, blue, alpha); return; }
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
    if (app->ops && app->ops->end_frame) { app->ops->end_frame(app); return; }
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






void draw_mesh_world(GfxApp* app, int camera_handle, int mesh_handle,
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

void draw_mesh_colored(GfxApp* app, int camera_handle, int mesh_handle,
                              const float* color, double x, double y, double z, double sx,
                              double sy, double sz, int unlit) {
    const Mat4 world = scale_translation_matrix(x, y, z, sx, sy, sz);
    draw_mesh_world(app, camera_handle, mesh_handle, color, &world, unlit);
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