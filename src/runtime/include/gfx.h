#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int vyx_gfx_create(int width, int height, const char* title, const char* backend);
void vyx_gfx_begin_frame(int app);
void vyx_gfx_clear(int app, double red, double green, double blue, double alpha);
void vyx_gfx_end_frame(int app);
int vyx_gfx_should_close(int app);
void vyx_gfx_destroy(int app);
void vyx_gfx_shutdown(void);
const char* vyx_gfx_last_error(void);

int vyx_gfx_create_camera(double fov_degrees, double near_plane, double far_plane);
void vyx_gfx_camera_look_at(int camera_handle, double eye_x, double eye_y, double eye_z,
                            double target_x, double target_y, double target_z);
int vyx_gfx_create_mesh(const float* vertices, int vertex_count, const uint32_t* indices,
                        int index_count);
int vyx_gfx_create_cube_mesh(double size);
int vyx_gfx_create_lit_material(double red, double green, double blue);
void vyx_gfx_draw(int app_handle, int camera_handle, int mesh_handle, int material_handle,
                  double x, double y, double z);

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
inline void destroy(int app) { vyx_gfx_destroy(app); }
inline void shutdown() { vyx_gfx_shutdown(); }
inline const char* lastError() { return vyx_gfx_last_error(); }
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
inline int createLitMaterial(double red, double green, double blue) {
    return vyx_gfx_create_lit_material(red, green, blue);
}
inline void draw(int appHandle, int cameraHandle, int meshHandle, int materialHandle,
                 double x, double y, double z) {
    vyx_gfx_draw(appHandle, cameraHandle, meshHandle, materialHandle, x, y, z);
}

}  // namespace vyx::gfx
#endif
