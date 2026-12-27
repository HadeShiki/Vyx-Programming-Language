#pragma once

#include "gfx_types.h"

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <math.h>
#include <string.h>

/* Shared implementation helpers for the runtime graphics backend. */

void set_error(const char* message);
void clear_error(void);
void set_error_text(const char* prefix, const char* detail);
int reserve_array(void*** array, size_t* capacity, size_t needed);
int push_app(GfxApp* app);
int push_mesh(const MeshData* mesh);
int push_material(const Material* material);
int push_camera(const Camera* camera);
GfxApp* find_app(int handle);
double monotonic_seconds(void);
void update_mouse(GfxApp* app, double x, double y);
void init_app_state(GfxApp* app);
int key_from_name(const char* key);
int key_from_sdl(int32_t symbol);
float color_channel(double value);
Mat4 multiply_mat4(const Mat4* a, const Mat4* b);
Mat4 scale_translation_matrix(double x, double y, double z, double sx, double sy, double sz);
Mat4 translation_matrix(double x, double y, double z);
Mat4 scale_matrix(double sx, double sy, double sz);
Mat4 rotation_x_matrix(double degrees);
Mat4 rotation_y_matrix(double degrees);
Mat4 rotation_z_matrix(double degrees);
Mat4 shape_matrix(const VyxGfxShape* shape);
Vec3 normalize_vec3(Vec3 value);
Vec3 cross_vec3(Vec3 a, Vec3 b);
double dot_vec3(Vec3 a, Vec3 b);
Mat4 look_at_matrix(const Camera* camera);
Mat4 perspective_matrix(double fov_degrees, double aspect, double near_plane, double far_plane);
void append_vertex(float* data, size_t* count, float x, float y, float z, float nx, float ny, float nz, float u, float v);
void fill_cube_vertices(float* data, float half, size_t* count);
void fill_cube_indices(uint32_t* data);
uint32_t mesh_vertex(MeshBuilder* builder, double x, double y, double z, double nx, double ny, double nz, double u, double v);
void mesh_triangle(MeshBuilder* builder, uint32_t a, uint32_t b, uint32_t c);
int mesh_builder_finish(MeshBuilder* builder);
int make_plane_mesh(void);
int make_cube_mesh(void);
int make_sphere_mesh(void);
int make_cylinder_mesh(void);
int make_cone_mesh(void);
int make_torus_mesh(void);
int builtin_mesh_handle(int kind);
uint32_t pack_rgba(float red, float green, float blue, float alpha);
uint32_t* pixel_buffer(GfxApp* app);
void soft_fill_rect(GfxApp* app, double x, double y, double width, double height, float red, float green, float blue);
double edge_function(double ax, double ay, double bx, double by, double px, double py);
void soft_fill_triangle(GfxApp* app, const double points[3][2], float red, float green, float blue);
void soft_line(GfxApp* app, double x1, double y1, double x2, double y2, float red, float green, float blue);
void soft_clear(GfxApp* app, double red, double green, double blue, double alpha);
void soft_begin_frame(GfxApp* app);
void transform_point(const Mat4* matrix, float x, float y, float z, float* ox, float* oy, float* oz, float* ow);
int clip_polygon(const ClipVertex* input, int count, ClipVertex* output, int plane);
void soft_raster_screen_triangle(GfxApp* app, const ScreenVertex* v0, const ScreenVertex* v1, const ScreenVertex* v2);
int viewport_vertex(GfxApp* app, const ClipVertex* input, ScreenVertex* output);
void soft_draw_mesh(GfxApp* app, const Camera* camera, const MeshData* mesh, const float* color, const Mat4* world, int unlit);
int soft_save_bmp(GfxApp* app, const char* path);
void set_error_hr(const char* prefix, HRESULT hr);
int key_from_vk(WPARAM vk);
LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
void pump_d3d_messages(GfxApp* app);
int ensure_window_class(HINSTANCE instance);
wchar_t* to_wide(const char* text);
void release_gpu_meshes(GfxApp* app);
void release_d3d(GfxApp* app);
int compile_shader(const char* entry_point, const char* target, ID3DBlob** blob);
int create_render_resources(GfxApp* app, int width, int height);
GpuMesh* ensure_gpu_mesh(GfxApp* app, int mesh_handle);
int upload_constants(GfxApp* app, const DrawConstants* constants);
void flush_ui_batch(GfxApp* app);
Vertex d3d_ui_vertex(GfxApp* app, double x, double y, float red, float green, float blue);
void append_ui_vertices(GfxApp* app, const Vertex* vertices, size_t count);
void flush_instances(GfxApp* app);
void append_instance(GfxApp* app, int camera_handle, int mesh_handle, const VyxGfxShape* shape);
void draw_d3d_gpu_mesh(GfxApp* app, const Camera* camera, GpuMesh* gpu_mesh, const float* color, const Mat4* world, int unlit);
int create_d3d_app(int width, int height, const char* title);
void* sdl_load_library(const char* const* names, size_t count);
void sdl_unload_library(void* library);
int sdl_bind_symbol(void* library, const char* name, void* target, size_t size);
int sdl_api_load(SdlApi* api);
int sdl_presenter_open(const char* title, int width, int height, uint8_t* pixels, SdlPresenter** out);
void sdl_presenter_close(SdlPresenter* presenter);
void sdl_presenter_poll(GfxApp* app);
void sdl_presenter_present(GfxApp* app);
void release_soft(GfxApp* app);
void release_app(GfxApp* app);
int create_software_app(int width, int height, const char* title);
void draw_mesh_world(GfxApp* app, int camera_handle, int mesh_handle, const float* color, const Mat4* world, int unlit);
void draw_mesh_colored(GfxApp* app, int camera_handle, int mesh_handle, const float* color, double x, double y, double z, double sx, double sy, double sz, int unlit);

/* Runtime-owned global state (shared by gfx.c and the 2d/3d API TUs). */
extern char* last_error_text;
extern GfxApp** apps;
extern size_t app_count;
extern size_t app_capacity;
extern MeshData* meshes;
extern size_t mesh_count;
extern size_t mesh_capacity;
extern Material* materials;
extern size_t material_count;
extern size_t material_capacity;
extern Camera* cameras;
extern size_t camera_count;
extern size_t camera_capacity;
extern int shape_mesh_handles[VYX_GFX_SHAPE_COUNT];

void d3d_begin_frame(GfxApp* app);
void d3d_clear(GfxApp* app, double red, double green, double blue, double alpha);
void d3d_end_frame(GfxApp* app);
const GfxBackend* gfx_d3d11_backend(void);
const GfxBackend* gfx_vulkan_backend(void);
int create_vulkan_app(int width, int height, const char* title);

