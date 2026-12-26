#pragma once

namespace vyx::lsp {

inline const char* const kKeywords[] = {
    "let", "const", "fn", "return", "if", "else", "while", "for",
    "break", "continue", "import", "nil", "true", "false",
};

inline const char* const kBuiltins[] = {
    /* stdlib natives (vm.cpp registerNative) */
    "math_sqrt", "math_sin", "math_cos", "math_pow",
    "math_floor", "math_ceil", "math_abs",
    "time_now", "time_sleep_ms",
    "random_seed", "random_int", "random_double",
    "fs_exists", "fs_list_dir", "fs_read_file", "fs_write_file", "fs_remove",
    "gc_unlock", "gc_lock", "gc_is_unlocked", "gc_collect", "gc_collect_force",
    "gc_verify", "gc_alloc_raw", "gc_free_raw",
    "gfx_create", "gfx_begin_frame", "gfx_clear", "gfx_end_frame", "gfx_last_error",
    "gfx_camera", "gfx_camera_look_at", "gfx_mesh_create", "gfx_mesh_cube",
    "gfx_material_lit", "gfx_material_unlit", "gfx_draw",
    "gfx_rect", "gfx_line", "gfx_tri", "gfx_cube",
    "gfx_shape", "gfx_circle", "gfx_ring",
    "gfx_backend", "gfx_width", "gfx_height", "gfx_save_bmp",
    "gfx_should_close", "gfx_destroy",
    "gfx_poll", "gfx_elapsed", "gfx_delta_time",
    "gfx_key_down", "gfx_key_pressed",
    "gfx_mouse_x", "gfx_mouse_y", "gfx_mouse_delta_x", "gfx_mouse_delta_y",
    "gfx_mesh_quad", "gfx_mesh_destroy", "gfx_set_light_direction", "gfx_set_light_color",
    "gfx_map",
    /* opcode/language builtins */
    "print", "len", "newArray", "newDict",
    "strCharAt", "strSubstr", "strContains", "strIndexOf", "strEqual",
};

}  // namespace vyx::lsp
