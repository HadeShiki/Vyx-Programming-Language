#include "../gfx_internal.h"
#include "../gfx_backend.h"

static void software_begin_frame(GfxApp* app);

const GfxBackend gfx_software_backend_ops = {
    "software",
    create_software_app,
    release_soft,
    software_begin_frame,
    soft_clear,
    sdl_presenter_present,
};

const GfxBackend* gfx_software_backend(void) { return &gfx_software_backend_ops; }

static void software_begin_frame(GfxApp* app) {
    sdl_presenter_poll(app);
    soft_begin_frame(app);
}

#define VYX_SDL_BIND(api, field, symbol_name) \
    sdl_bind_symbol((api)->library, symbol_name, &(api)->field, sizeof((api)->field))

void* sdl_load_library(const char* const* names, size_t count) {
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

void sdl_unload_library(void* library) {
    if (!library) return;
#if defined(_WIN32)
    FreeLibrary((HMODULE)library);
#else
    dlclose(library);
#endif
}

int sdl_bind_symbol(void* library, const char* name, void* target, size_t size) {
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

int sdl_api_load(SdlApi* api) {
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

int sdl_presenter_open(const char* title, int width, int height, uint8_t* pixels,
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

void sdl_presenter_close(SdlPresenter* presenter) {
    if (!presenter) return;
    presenter->api.free_surface(presenter->frame_surface);
    presenter->api.destroy_window(presenter->window);
    presenter->api.quit();
    sdl_unload_library(presenter->api.library);
    free(presenter);
}

void sdl_presenter_poll(GfxApp* app) {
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

void sdl_presenter_present(GfxApp* app) {
    SdlPresenter* presenter = app ? app->presenter : NULL;
    if (!presenter) return;
    void* target = presenter->api.get_window_surface(presenter->window);
    if (!target) return;
    presenter->api.blit(presenter->frame_surface, NULL, target, NULL);
    presenter->api.update_window_surface(presenter->window);
}

void release_soft(GfxApp* app) {
    free(app->pixels);
    free(app->depth);
    app->pixels = NULL;
    app->depth = NULL;
}

int create_software_app(int width, int height, const char* title) {
    GfxApp* app = (GfxApp*)calloc(1, sizeof(GfxApp));
    if (!app) {
        set_error("out of memory");
        return 0;
    }
      app->backend = kBackendSoftware;
      app->ops = gfx_software_backend();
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

void soft_fill_rect(GfxApp* app, double x, double y, double width, double height,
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

double edge_function(double ax, double ay, double bx, double by, double px, double py) {
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

void soft_fill_triangle(GfxApp* app, const double points[3][2], float red, float green,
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

void soft_line(GfxApp* app, double x1, double y1, double x2, double y2, float red,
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

void soft_clear(GfxApp* app, double red, double green, double blue, double alpha) {
    if (!app->pixels) return;
    const uint32_t color =
        pack_rgba(color_channel(red), color_channel(green), color_channel(blue),
                  color_channel(alpha));
    const size_t count = (size_t)app->width * (size_t)app->height;
    uint32_t* pixels = pixel_buffer(app);
    for (size_t i = 0; i < count; ++i) pixels[i] = color;
}

void soft_begin_frame(GfxApp* app) {
    if (!app->depth) return;
    const size_t count = (size_t)app->width * (size_t)app->height;
    for (size_t i = 0; i < count; ++i) app->depth[i] = 1.0f;
}

void transform_point(const Mat4* matrix, float x, float y, float z, float* ox,
                            float* oy, float* oz, float* ow) {
    *ox = x * matrix->m[0] + y * matrix->m[4] + z * matrix->m[8] + matrix->m[12];
    *oy = x * matrix->m[1] + y * matrix->m[5] + z * matrix->m[9] + matrix->m[13];
    *oz = x * matrix->m[2] + y * matrix->m[6] + z * matrix->m[10] + matrix->m[14];
    *ow = x * matrix->m[3] + y * matrix->m[7] + z * matrix->m[11] + matrix->m[15];
}

int clip_polygon(const ClipVertex* input, int count, ClipVertex* output, int plane) {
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

void soft_raster_screen_triangle(GfxApp* app, const ScreenVertex* v0,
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

int viewport_vertex(GfxApp* app, const ClipVertex* input, ScreenVertex* output) {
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

void soft_draw_mesh(GfxApp* app, const Camera* camera, const MeshData* mesh,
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

int soft_save_bmp(GfxApp* app, const char* path) {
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

uint32_t* pixel_buffer(GfxApp* app) {
    return (uint32_t*)app->pixels;
}

uint32_t pack_rgba(float red, float green, float blue, float alpha) {
    const uint32_t r = (uint32_t)(red * 255.0f + 0.5f) & 255u;
    const uint32_t g = (uint32_t)(green * 255.0f + 0.5f) & 255u;
    const uint32_t b = (uint32_t)(blue * 255.0f + 0.5f) & 255u;
    const uint32_t a = (uint32_t)(alpha * 255.0f + 0.5f) & 255u;
    return r | (g << 8) | (b << 16) | (a << 24);
}

