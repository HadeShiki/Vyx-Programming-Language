#pragma once

#include <stdint.h>

#ifdef __cplusplus
#include <cstdint>
#endif

#ifdef __cplusplus
extern "C" {
#endif

int vyx_gfx_create(int width, int height, const char* title, const char* backend);
void vyx_gfx_begin_frame(int app);
void vyx_gfx_clear(int app, double red, double green, double blue, double alpha);
void vyx_gfx_end_frame(int app);
int vyx_gfx_should_close(int app);
void vyx_gfx_poll(int app);
double vyx_gfx_elapsed(int app);
double vyx_gfx_delta_time(int app);
void vyx_gfx_destroy(int app);
void vyx_gfx_shutdown(void);
const char* vyx_gfx_last_error(void);
const char* vyx_gfx_backend(int app);
int vyx_gfx_width(int app);
int vyx_gfx_height(int app);
const uint8_t* vyx_gfx_pixels(int app);
int vyx_gfx_save_bmp(int app, const char* path);

enum VyxGfxShapeKind {
    VYX_GFX_PLANE = 0,
    VYX_GFX_CUBE = 1,
    VYX_GFX_SPHERE = 2,
    VYX_GFX_CYLINDER = 3,
    VYX_GFX_CONE = 4,
    VYX_GFX_TORUS = 5,
    VYX_GFX_SHAPE_COUNT = 6,
};

typedef struct VyxGfxShape {
    double x;
    double y;
    double z;
    double rx;
    double ry;
    double rz;
    double sx;
    double sy;
    double sz;
    double red;
    double green;
    double blue;
} VyxGfxShape;

int vyx_gfx_create_camera(double fov_degrees, double near_plane, double far_plane);
void vyx_gfx_camera_look_at(int camera_handle, double eye_x, double eye_y, double eye_z,
                            double target_x, double target_y, double target_z);
int vyx_gfx_create_mesh(const float* vertices, int vertex_count, const uint32_t* indices,
                        int index_count);
int vyx_gfx_create_cube_mesh(double size);
int vyx_gfx_create_quad_mesh(double width, double height);
void vyx_gfx_destroy_mesh(int mesh);
int vyx_gfx_create_lit_material(double red, double green, double blue);
int vyx_gfx_create_unlit_material(double red, double green, double blue);
void vyx_gfx_destroy_material(int material);
void vyx_gfx_set_light_direction(int app, double x, double y, double z);
void vyx_gfx_set_light_color(int app, double red, double green, double blue);
void vyx_gfx_draw(int app_handle, int camera_handle, int mesh_handle, int material_handle,
                  double x, double y, double z);
void vyx_gfx_rect(int app_handle, double x, double y, double width, double height,
                  double red, double green, double blue);
void vyx_gfx_line(int app_handle, double x1, double y1, double x2, double y2,
                  double red, double green, double blue);
void vyx_gfx_tri(int app_handle, double x1, double y1, double x2, double y2,
                 double x3, double y3, double red, double green, double blue);
void vyx_gfx_cube(int app_handle, int camera_handle, double x, double y, double z,
                  double size, double red, double green, double blue);
void vyx_gfx_shape(int app_handle, int camera_handle, int kind, const VyxGfxShape* shape);
void vyx_gfx_circle(int app_handle, double cx, double cy, double radius,
                    double red, double green, double blue);
void vyx_gfx_ring(int app_handle, double cx, double cy, double inner_radius, double outer_radius,
                  double red, double green, double blue);
int vyx_gfx_key_down(int app, const char* key);
int vyx_gfx_key_pressed(int app, const char* key);
double vyx_gfx_mouse_x(int app);
double vyx_gfx_mouse_y(int app);
double vyx_gfx_mouse_delta_x(int app);
double vyx_gfx_mouse_delta_y(int app);
int vyx_gfx_map_point(int app, int camera, double x, double y, double z, double* out_x,
                      double* out_y, double* out_depth);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
namespace vyx::gfx {

inline int create(int width, int height, const char* title, const char* backend) {
    return vyx_gfx_create(width, height, title, backend);
}
inline void beginFrame(int app) { vyx_gfx_begin_frame(app); }
inline void clear(int app, double red, double green, double blue, double alpha) {
    vyx_gfx_clear(app, red, green, blue, alpha);
}
inline void endFrame(int app) { vyx_gfx_end_frame(app); }
inline bool shouldClose(int app) { return vyx_gfx_should_close(app) != 0; }
inline void poll(int app) { vyx_gfx_poll(app); }
inline double elapsed(int app) { return vyx_gfx_elapsed(app); }
inline double deltaTime(int app) { return vyx_gfx_delta_time(app); }
inline void destroy(int app) { vyx_gfx_destroy(app); }
inline void shutdown() { vyx_gfx_shutdown(); }
inline const char* lastError() { return vyx_gfx_last_error(); }
inline const char* backend(int app) { return vyx_gfx_backend(app); }
inline int width(int app) { return vyx_gfx_width(app); }
inline int height(int app) { return vyx_gfx_height(app); }
inline const uint8_t* pixels(int app) { return vyx_gfx_pixels(app); }
inline bool saveBmp(int app, const char* path) { return vyx_gfx_save_bmp(app, path) != 0; }
inline int createCamera(double fovDegrees, double nearPlane, double farPlane) {
    return vyx_gfx_create_camera(fovDegrees, nearPlane, farPlane);
}
inline void cameraLookAt(int cameraHandle, double eyeX, double eyeY, double eyeZ,
                         double targetX, double targetY, double targetZ) {
    vyx_gfx_camera_look_at(cameraHandle, eyeX, eyeY, eyeZ, targetX, targetY, targetZ);
}
inline int createMesh(const float* vertices, int vertexCount, const std::uint32_t* indices,
                      int indexCount) {
    return vyx_gfx_create_mesh(vertices, vertexCount, indices, indexCount);
}
inline int createCubeMesh(double size) { return vyx_gfx_create_cube_mesh(size); }
inline int createQuadMesh(double width, double height) {
    return vyx_gfx_create_quad_mesh(width, height);
}
inline void destroyMesh(int mesh) { vyx_gfx_destroy_mesh(mesh); }
inline int createLitMaterial(double red, double green, double blue) {
    return vyx_gfx_create_lit_material(red, green, blue);
}
inline int createUnlitMaterial(double red, double green, double blue) {
    return vyx_gfx_create_unlit_material(red, green, blue);
}
inline void destroyMaterial(int material) { vyx_gfx_destroy_material(material); }
inline void setLightDirection(int app, double x, double y, double z) {
    vyx_gfx_set_light_direction(app, x, y, z);
}
inline void setLightColor(int app, double red, double green, double blue) {
    vyx_gfx_set_light_color(app, red, green, blue);
}
inline void draw(int appHandle, int cameraHandle, int meshHandle, int materialHandle,
                 double x, double y, double z) {
    vyx_gfx_draw(appHandle, cameraHandle, meshHandle, materialHandle, x, y, z);
}
inline void rect(int app, double x, double y, double width, double height,
                 double red, double green, double blue) {
    vyx_gfx_rect(app, x, y, width, height, red, green, blue);
}
inline void line(int app, double x1, double y1, double x2, double y2,
                 double red, double green, double blue) {
    vyx_gfx_line(app, x1, y1, x2, y2, red, green, blue);
}
inline void tri(int app, double x1, double y1, double x2, double y2,
                double x3, double y3, double red, double green, double blue) {
    vyx_gfx_tri(app, x1, y1, x2, y2, x3, y3, red, green, blue);
}
inline void cube(int app, int camera, double x, double y, double z, double size,
                 double red, double green, double blue) {
    vyx_gfx_cube(app, camera, x, y, z, size, red, green, blue);
}
inline void shape(int app, int camera, int kind, const VyxGfxShape& attributes) {
    vyx_gfx_shape(app, camera, kind, &attributes);
}
inline void circle(int app, double cx, double cy, double radius,
                   double red, double green, double blue) {
    vyx_gfx_circle(app, cx, cy, radius, red, green, blue);
}
inline void ring(int app, double cx, double cy, double innerRadius, double outerRadius,
                 double red, double green, double blue) {
    vyx_gfx_ring(app, cx, cy, innerRadius, outerRadius, red, green, blue);
}
inline bool keyDown(int app, const char* key) { return vyx_gfx_key_down(app, key) != 0; }
inline bool keyPressed(int app, const char* key) { return vyx_gfx_key_pressed(app, key) != 0; }
inline double mouseX(int app) { return vyx_gfx_mouse_x(app); }
inline double mouseY(int app) { return vyx_gfx_mouse_y(app); }
inline double mouseDeltaX(int app) { return vyx_gfx_mouse_delta_x(app); }
inline double mouseDeltaY(int app) { return vyx_gfx_mouse_delta_y(app); }
inline bool mapPoint(int app, int camera, double x, double y, double z, double* outX,
                     double* outY, double* outDepth) {
    return vyx_gfx_map_point(app, camera, x, y, z, outX, outY, outDepth) != 0;
}

}  // namespace vyx::gfx
#endif
