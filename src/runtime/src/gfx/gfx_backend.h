#pragma once

#include "gfx_types.h"

/* Backend interface. A backend implements these ops; the core and the 2d/3d
   API dispatch through app->ops. Adding a backend (Vulkan/Metal/custom CPU
   rasterizer for Vyx) means filling one GfxBackend, not editing core paths. */
typedef struct GfxBackend {
    const char* name;
    int (*create)(int width, int height, const char* title);
    void (*destroy)(GfxApp* app);
    void (*begin_frame)(GfxApp* app);
    void (*clear)(GfxApp* app, double red, double green, double blue, double alpha);
    void (*end_frame)(GfxApp* app);
} GfxBackend;

const GfxBackend* gfx_software_backend(void);
#if defined(_WIN32)
const GfxBackend* gfx_d3d11_backend(void);
#endif
