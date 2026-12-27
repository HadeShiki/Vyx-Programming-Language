#include "../gfx_internal.h"
#include "../gfx_backend.h"

#if defined(_WIN32)
#include <windows.h>
#endif
#include <vulkan/vulkan.h>

#include <stdlib.h>
#include <string.h>

static void vulkan_begin_frame(GfxApp* app) {
    (void)app;
}

static void vulkan_clear(GfxApp* app, double red, double green, double blue, double alpha) {
    (void)app; (void)red; (void)green; (void)blue; (void)alpha;
}

static void vulkan_end_frame(GfxApp* app) {
    (void)app;
}

static void release_vulkan(GfxApp* app) {
    (void)app;
}

int create_vulkan_app(int width, int height, const char* title) {
    (void)width; (void)height; (void)title;
    set_error("vulkan backend not yet implemented");
    return 0;
}

const GfxBackend gfx_vulkan_backend_ops = {
    "vulkan",
    create_vulkan_app,
    release_vulkan,
    vulkan_begin_frame,
    vulkan_clear,
    vulkan_end_frame,
};

const GfxBackend* gfx_vulkan_backend(void) { return &gfx_vulkan_backend_ops; }