" Vyx syntax highlighting
" Maintainer: Vyx project

if exists("b:current_syntax")
    finish
endif

syn case match

syn keyword vyxKeyword let fn import return if else while for do enum struct try catch break continue var loop switch match type async await yield throw nil
syn keyword vyxConstant true false null
syn keyword vyxType i32 i64 f32 f64 bool string array dict void auto
syn keyword vyxBuiltin print newArray len strCharAt strSubstr strContains strIndexOf strSplit math_sqrt math_sin math_cos math_pow math_floor math_ceil math_abs time_now time_sleep_ms random_seed random_int random_double fs_exists fs_list_dir fs_read_file fs_write_file fs_remove gc_unlock gc_lock gc_is_unlocked gc_collect gc_collect_force gc_verify gc_alloc_raw gc_free_raw gfx_create gfx_begin_frame gfx_clear gfx_end_frame gfx_last_error gfx_camera gfx_camera_look_at gfx_mesh_create gfx_mesh_cube gfx_material_lit gfx_draw gfx_rect gfx_line gfx_tri gfx_cube gfx_shape gfx_circle gfx_ring gfx_backend gfx_width gfx_height gfx_save_bmp gfx_should_close gfx_destroy
syn keyword vyxAttribute gc optimize debug allow native target module version inline noinline pure deprecated export noreturn nocapture hot cold unsafe packed

syn region vyxComment start="//" end="$"
syn region vyxComment start="/\\*" end="\\*/" contains=@NoSpell
syn region vyxString start=+"+ end=+"+ skip=+\\\\"+\\\|\\"+ contains=vyxEscape
syn region vyxChar start=+'+ end=+'+ skip=+\\\\'+\\\|\\'+

syn match vyxEscape "\\\\([nrt\\\\\"'])"
syn match vyxNumber "\\<\\d\\+\\.\\d\\+\\>" contains=vyxFloat
syn match vyxNumber "\\<\\d\\+\\>"
syn region vyxFloat start="\\." end="$" contains=vyxNumber

syn match vyxOperator "===\|==\|!=\|<=\|>=\|&&\||||\|\+\|-\|\*\|/\|%\|!\|<\|>\|+=\|-=\|\*=\|/=\|%=\|="
syn match vyxPunctuation "(\|)\|{\|}\|\[\]\|\.\|,\|:"

syn match vyxAttributeMarker "!\?\[\ze[a-zA-Z_]"
syn match vyxIdentifier "[a-zA-Z_][a-zA-Z0-9_]*"

hi def link vyxComment Comment
hi def link vyxString String
hi def link vyxEscape SpecialChar
hi def link vyxNumber Number
hi def link vyxFloat Float
hi def link vyxKeyword Keyword
hi def link vyxConstant Constant
hi def link vyxType Type
hi def link vyxBuiltin Function
hi def link vyxAttribute Keyword
hi def link vyxAttributeMarker PreProc
hi def link vyxOperator Operator
hi def link vyxPunctuation Delimiter
hi def link vyxIdentifier Identifier

let b:current_syntax = "vyx"
