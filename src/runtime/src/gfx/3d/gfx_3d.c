#include "../gfx_internal.h"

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

