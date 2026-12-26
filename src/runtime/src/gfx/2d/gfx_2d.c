#include "../gfx_internal.h"

void vyx_gfx_circle(int app_handle, double cx, double cy, double radius,
                    double red, double green, double blue) {
    GfxApp* app = find_app(app_handle);
    if (!app || radius <= 0.0) return;
    const float r = color_channel(red);
    const float g = color_channel(green);
    const float b = color_channel(blue);
    const int segments = 48;
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        flush_instances(app);
        Vertex vertices[3 * 48];
        for (int i = 0; i < segments; ++i) {
            const double a0 = 2.0 * kPi * (double)i / (double)segments;
            const double a1 = 2.0 * kPi * (double)(i + 1) / (double)segments;
            vertices[i * 3 + 0] = d3d_ui_vertex(app, cx, cy, r, g, b);
            vertices[i * 3 + 1] = d3d_ui_vertex(app, cx + cos(a0) * radius,
                                                 cy + sin(a0) * radius, r, g, b);
            vertices[i * 3 + 2] = d3d_ui_vertex(app, cx + cos(a1) * radius,
                                                 cy + sin(a1) * radius, r, g, b);
        }
        append_ui_vertices(app, vertices, (size_t)(segments * 3));
        return;
    }
#endif
    if (app->backend == kBackendSoftware) {
        for (int i = 0; i < segments; ++i) {
            const double a0 = 2.0 * kPi * (double)i / (double)segments;
            const double a1 = 2.0 * kPi * (double)(i + 1) / (double)segments;
            const double points[3][2] = {
                {cx, cy},
                {cx + cos(a0) * radius, cy + sin(a0) * radius},
                {cx + cos(a1) * radius, cy + sin(a1) * radius},
            };
            soft_fill_triangle(app, points, r, g, b);
        }
    }
}

void vyx_gfx_ring(int app_handle, double cx, double cy, double inner_radius, double outer_radius,
                  double red, double green, double blue) {
    GfxApp* app = find_app(app_handle);
    if (!app || outer_radius <= 0.0 || inner_radius < 0.0 || inner_radius >= outer_radius) return;
    const float r = color_channel(red);
    const float g = color_channel(green);
    const float b = color_channel(blue);
    const int segments = 48;
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        flush_instances(app);
        Vertex vertices[6 * 48];
        for (int i = 0; i < segments; ++i) {
            const double a0 = 2.0 * kPi * (double)i / (double)segments;
            const double a1 = 2.0 * kPi * (double)(i + 1) / (double)segments;
            const double outer0_x = cx + cos(a0) * outer_radius;
            const double outer0_y = cy + sin(a0) * outer_radius;
            const double outer1_x = cx + cos(a1) * outer_radius;
            const double outer1_y = cy + sin(a1) * outer_radius;
            const double inner0_x = cx + cos(a0) * inner_radius;
            const double inner0_y = cy + sin(a0) * inner_radius;
            const double inner1_x = cx + cos(a1) * inner_radius;
            const double inner1_y = cy + sin(a1) * inner_radius;
            vertices[i * 6 + 0] = d3d_ui_vertex(app, outer0_x, outer0_y, r, g, b);
            vertices[i * 6 + 1] = d3d_ui_vertex(app, outer1_x, outer1_y, r, g, b);
            vertices[i * 6 + 2] = d3d_ui_vertex(app, inner1_x, inner1_y, r, g, b);
            vertices[i * 6 + 3] = d3d_ui_vertex(app, outer0_x, outer0_y, r, g, b);
            vertices[i * 6 + 4] = d3d_ui_vertex(app, inner1_x, inner1_y, r, g, b);
            vertices[i * 6 + 5] = d3d_ui_vertex(app, inner0_x, inner0_y, r, g, b);
        }
        append_ui_vertices(app, vertices, (size_t)(segments * 6));
        return;
    }
#endif
    if (app->backend == kBackendSoftware) {
        for (int i = 0; i < segments; ++i) {
            const double a0 = 2.0 * kPi * (double)i / (double)segments;
            const double a1 = 2.0 * kPi * (double)(i + 1) / (double)segments;
            const double outer0[2] = {cx + cos(a0) * outer_radius, cy + sin(a0) * outer_radius};
            const double outer1[2] = {cx + cos(a1) * outer_radius, cy + sin(a1) * outer_radius};
            const double inner0[2] = {cx + cos(a0) * inner_radius, cy + sin(a0) * inner_radius};
            const double inner1[2] = {cx + cos(a1) * inner_radius, cy + sin(a1) * inner_radius};
            const double first[3][2] = {
                {outer0[0], outer0[1]}, {outer1[0], outer1[1]}, {inner1[0], inner1[1]},
            };
            const double second[3][2] = {
                {outer0[0], outer0[1]}, {inner1[0], inner1[1]}, {inner0[0], inner0[1]},
            };
            soft_fill_triangle(app, first, r, g, b);
            soft_fill_triangle(app, second, r, g, b);
        }
    }
}

void vyx_gfx_rect(int app_handle, double x, double y, double width, double height,
                  double red, double green, double blue) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    if (width < 0.0) { x += width; width = -width; }
    if (height < 0.0) { y += height; height = -height; }
    const float r = color_channel(red);
    const float g = color_channel(green);
    const float b = color_channel(blue);
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        const Vertex vertices[6] = {
            d3d_ui_vertex(app, x, y, r, g, b),
            d3d_ui_vertex(app, x + width, y, r, g, b),
            d3d_ui_vertex(app, x + width, y + height, r, g, b),
            d3d_ui_vertex(app, x, y, r, g, b),
            d3d_ui_vertex(app, x + width, y + height, r, g, b),
            d3d_ui_vertex(app, x, y + height, r, g, b),
        };
        flush_instances(app);
        append_ui_vertices(app, vertices, 6);
        return;
    }
#endif
    if (app->backend == kBackendSoftware) soft_fill_rect(app, x, y, width, height, r, g, b);
}

void vyx_gfx_line(int app_handle, double x1, double y1, double x2, double y2,
                  double red, double green, double blue) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    const double dx = x2 - x1;
    const double dy = y2 - y1;
    const double length = sqrt(dx * dx + dy * dy);
    if (length < 1e-9) return;
    const float r = color_channel(red);
    const float g = color_channel(green);
    const float b = color_channel(blue);
    const double half = 0.75;
    const double ox = -dy / length * half;
    const double oy = dx / length * half;
    const double points[6][2] = {
        {x1 + ox, y1 + oy}, {x2 + ox, y2 + oy}, {x2 - ox, y2 - oy},
        {x1 + ox, y1 + oy}, {x2 - ox, y2 - oy}, {x1 - ox, y1 - oy},
    };
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        Vertex vertices[6];
        for (int i = 0; i < 6; ++i) {
            vertices[i] = d3d_ui_vertex(app, points[i][0], points[i][1], r, g, b);
        }
        flush_instances(app);
        append_ui_vertices(app, vertices, 6);
        return;
    }
#endif
    if (app->backend == kBackendSoftware) {
        const double first[3][2] = {{points[0][0], points[0][1]}, {points[1][0], points[1][1]},
                                    {points[2][0], points[2][1]}};
        const double second[3][2] = {{points[3][0], points[3][1]}, {points[4][0], points[4][1]},
                                     {points[5][0], points[5][1]}};
        soft_fill_triangle(app, first, r, g, b);
        soft_fill_triangle(app, second, r, g, b);
    }
}

void vyx_gfx_tri(int app_handle, double x1, double y1, double x2, double y2,
                 double x3, double y3, double red, double green, double blue) {
    GfxApp* app = find_app(app_handle);
    if (!app) return;
    const float r = color_channel(red);
    const float g = color_channel(green);
    const float b = color_channel(blue);
    const double points[3][2] = {{x1, y1}, {x2, y2}, {x3, y3}};
#if defined(_WIN32)
    if (app->backend == kBackendD3d11) {
        const Vertex vertices[3] = {
            d3d_ui_vertex(app, x1, y1, r, g, b),
            d3d_ui_vertex(app, x2, y2, r, g, b),
            d3d_ui_vertex(app, x3, y3, r, g, b),
        };
        flush_instances(app);
        append_ui_vertices(app, vertices, 3);
        return;
    }
#endif
    if (app->backend == kBackendSoftware) soft_fill_triangle(app, points, r, g, b);
}

