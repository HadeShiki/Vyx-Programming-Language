#![no_std]

extern crate alloc;

use alloc::boxed::Box;
use alloc::ffi::CString;
use alloc::format;
use alloc::string::{String, ToString};
use alloc::vec::Vec;
use core::ffi::{CStr, c_char, c_double, c_int, c_longlong, c_ulonglong, c_void};
use core::ptr;

extern "C" {
    fn vyxrt_raise(message: *const c_char);
    fn puts(s: *const c_char) -> c_int;
    fn getchar() -> c_int;
    fn strtoll(s: *const c_char, end: *mut *mut c_char, base: c_int) -> c_longlong;
    fn strtod(s: *const c_char, end: *mut *mut c_char) -> c_double;
    fn strlen(s: *const c_char) -> usize;
    fn strcmp(a: *const c_char, b: *const c_char) -> c_int;
    fn exit(code: c_int);
    fn sqrt(x: c_double) -> c_double;
    fn sin(x: c_double) -> c_double;
    fn cos(x: c_double) -> c_double;
    fn pow(x: c_double, y: c_double) -> c_double;
    fn floor(x: c_double) -> c_double;
    fn ceil(x: c_double) -> c_double;
    fn fabs(x: c_double) -> c_double;
    fn malloc(size: usize) -> *mut c_void;
    fn free(ptr: *mut c_void);
    fn realloc(ptr: *mut c_void, size: usize) -> *mut c_void;
    fn calloc(nmemb: usize, size: usize) -> *mut c_void;
}

struct CAllocator;

unsafe impl alloc::alloc::GlobalAlloc for CAllocator {
    unsafe fn alloc(&self, layout: alloc::alloc::Layout) -> *mut u8 {
        malloc(layout.size()) as *mut u8
    }
    unsafe fn dealloc(&self, ptr: *mut u8, _layout: alloc::alloc::Layout) {
        free(ptr as *mut c_void);
    }
    unsafe fn realloc(&self, ptr: *mut u8, _layout: alloc::alloc::Layout, new_size: usize) -> *mut u8 {
        realloc(ptr as *mut c_void, new_size) as *mut u8
    }
    unsafe fn alloc_zeroed(&self, layout: alloc::alloc::Layout) -> *mut u8 {
        calloc(1, layout.size()) as *mut u8
    }
}

#[global_allocator]
static ALLOCATOR: CAllocator = CAllocator;

#[panic_handler]
fn rust_panic(_: &core::panic::PanicInfo) -> ! {
    unsafe { vyxrt_raise(b"rust panic\0".as_ptr() as *const c_char); }
    loop {}
}

#[no_mangle]
pub extern "C" fn rust_eh_personality(
    _version: i32,
    _actions: u32,
    _exception_class: u64,
    _exception_object: *mut c_void,
    _context: *mut c_void,
) -> i32 {
    0
}

#[repr(C)]
pub struct VyxUpvalue {
    closed: c_int,
    value: *mut c_void,
}

#[repr(C)]
pub struct VyxClosure {
    fn_ptr: *mut c_void,
    num_upvalues: c_int,
    cells: *mut *mut VyxUpvalue,
}

static mut RNG_STATE: u64 = 88172645463325252;

fn to_cstring(bytes: Vec<u8>) -> *mut c_char {
    CString::new(bytes).unwrap_or_else(|_| CString::new("").unwrap()).into_raw()
}

#[no_mangle]
pub extern "C" fn vyxrt_print_int(value: c_longlong) {
    let s = CString::new(value.to_string()).unwrap();
    unsafe { puts(s.as_ptr()); }
}

#[no_mangle]
pub extern "C" fn vyxrt_print_double(value: c_double) {
    let s = CString::new(value.to_string()).unwrap();
    unsafe { puts(s.as_ptr()); }
}

#[no_mangle]
pub extern "C" fn vyxrt_print_str(text: *const c_char) {
    if text.is_null() {
        unsafe { puts(b"nil\0".as_ptr() as *const c_char); }
    } else {
        unsafe { puts(text); }
    }
}

#[no_mangle]
pub extern "C" fn vyxrt_read_line() -> *mut c_char {
    let mut bytes = Vec::new();
    loop {
        let c = unsafe { getchar() };
        if c == -1 {
            break;
        }
        if c == '\n' as i32 {
            break;
        }
        bytes.push(c as u8);
    }
    while bytes.last() == Some(&b'\r') {
        bytes.pop();
    }
    to_cstring(bytes)
}

#[no_mangle]
pub extern "C" fn vyxrt_read_int() -> c_longlong {
    let line = vyxrt_read_line();
    if line.is_null() {
        return 0;
    }
    let v: c_longlong = unsafe { strtoll(line, ptr::null_mut(), 10) };
    unsafe { drop(Box::from_raw(line as *mut c_char)); }
    v
}

#[no_mangle]
pub extern "C" fn vyxrt_read_double() -> c_double {
    let line = vyxrt_read_line();
    if line.is_null() {
        return 0.0;
    }
    let v: c_double = unsafe { strtod(line, ptr::null_mut()) };
    unsafe { drop(Box::from_raw(line as *mut c_char)); }
    v
}

#[no_mangle]
pub extern "C" fn vyxrt_str_len(text: *const c_char) -> c_longlong {
    if text.is_null() {
        return 0;
    }
    match unsafe { CStr::from_ptr(text) }.to_str() {
        Ok(s) => s.chars().count() as c_longlong,
        Err(_) => unsafe { strlen(text) as c_longlong },
    }
}

#[no_mangle]
pub extern "C" fn vyxrt_str_char_at(text: *const c_char, index: c_longlong) -> *mut c_char {
    if text.is_null() || index < 0 {
        return CString::new("").unwrap().into_raw();
    }
    let s = match unsafe { CStr::from_ptr(text) }.to_str() {
        Ok(s) => s,
        Err(_) => return CString::new("").unwrap().into_raw(),
    };
    match s.chars().nth(index as usize) {
        Some(c) => CString::new(c.to_string()).unwrap().into_raw(),
        None => CString::new("").unwrap().into_raw(),
    }
}

#[no_mangle]
pub extern "C" fn vyxrt_str_substr(text: *const c_char, start: c_longlong, length: c_longlong) -> *mut c_char {
    if text.is_null() {
        return CString::new("").unwrap().into_raw();
    }
    let s = match unsafe { CStr::from_ptr(text) }.to_str() {
        Ok(s) => s,
        Err(_) => return CString::new("").unwrap().into_raw(),
    };
    let chars: Vec<char> = s.chars().collect();
    let start = if start < 0 { 0 } else { start as usize };
    if start >= chars.len() {
        return CString::new("").unwrap().into_raw();
    }
    let end = if length < 0 { chars.len() } else { (start + length as usize).min(chars.len()) };
    let sub: String = chars[start..end].iter().collect();
    CString::new(sub).unwrap().into_raw()
}

#[no_mangle]
pub extern "C" fn vyxrt_str_contains(text: *const c_char, needle: *const c_char) -> c_int {
    if text.is_null() || needle.is_null() {
        return 0;
    }
    let s = match unsafe { CStr::from_ptr(text) }.to_str() {
        Ok(s) => s,
        Err(_) => return 0,
    };
    let n = match unsafe { CStr::from_ptr(needle) }.to_str() {
        Ok(n) => n,
        Err(_) => return 0,
    };
    if s.contains(n) { 1 } else { 0 }
}

#[no_mangle]
pub extern "C" fn vyxrt_str_index_of(text: *const c_char, needle: *const c_char) -> c_longlong {
    if text.is_null() || needle.is_null() {
        return -1;
    }
    let s = match unsafe { CStr::from_ptr(text) }.to_str() {
        Ok(s) => s,
        Err(_) => return -1,
    };
    let n = match unsafe { CStr::from_ptr(needle) }.to_str() {
        Ok(n) => n,
        Err(_) => return -1,
    };
    match s.find(n) {
        Some(pos) => s[..pos].chars().count() as c_longlong,
        None => -1,
    }
}

#[no_mangle]
pub extern "C" fn vyxrt_str_equal(a: *const c_char, b: *const c_char) -> c_int {
    if a.is_null() || b.is_null() {
        return (a == b) as c_int;
    }
    unsafe { (strcmp(a, b) == 0) as c_int }
}

#[no_mangle]
pub extern "C" fn vyxrt_fatal_div_zero() {
    unsafe { vyxrt_raise(b"division by zero\0".as_ptr() as *const c_char); }
}

#[no_mangle]
pub extern "C" fn vyxrt_fatal_overflow() {
    unsafe { vyxrt_raise(b"integer overflow\0".as_ptr() as *const c_char); }
}

#[no_mangle]
pub extern "C" fn vyxrt_exit(code: c_longlong) {
    unsafe { exit(code as c_int); }
}

#[no_mangle]
pub extern "C" fn vyxrt_concat(left: *const c_char, right: *const c_char) -> *mut c_char {
    let l = if left.is_null() { "" } else { unsafe { CStr::from_ptr(left) }.to_str().unwrap_or("") };
    let r = if right.is_null() { "" } else { unsafe { CStr::from_ptr(right) }.to_str().unwrap_or("") };
    CString::new(format!("{}{}", l, r)).unwrap().into_raw()
}

#[no_mangle]
pub extern "C" fn vyxrt_int_to_str(value: c_longlong) -> *mut c_char {
    CString::new(value.to_string()).unwrap().into_raw()
}

#[no_mangle]
pub extern "C" fn vyxrt_double_to_str(value: c_double) -> *mut c_char {
    CString::new(value.to_string()).unwrap().into_raw()
}

#[no_mangle]
pub extern "C" fn vyxrt_math_sqrt(x: c_double) -> c_double {
    if x >= 0.0 { unsafe { sqrt(x) } } else { 0.0 }
}

#[no_mangle]
pub extern "C" fn vyxrt_math_sin(x: c_double) -> c_double {
    unsafe { sin(x) }
}

#[no_mangle]
pub extern "C" fn vyxrt_math_cos(x: c_double) -> c_double {
    unsafe { cos(x) }
}

#[no_mangle]
pub extern "C" fn vyxrt_math_pow(x: c_double, y: c_double) -> c_double {
    unsafe { pow(x, y) }
}

#[no_mangle]
pub extern "C" fn vyxrt_math_floor(x: c_double) -> c_double {
    unsafe { floor(x) }
}

#[no_mangle]
pub extern "C" fn vyxrt_math_ceil(x: c_double) -> c_double {
    unsafe { ceil(x) }
}

#[no_mangle]
pub extern "C" fn vyxrt_math_abs(x: c_double) -> c_double {
    unsafe { fabs(x) }
}

#[no_mangle]
pub extern "C" fn vyxrt_random_seed(seed: c_ulonglong) {
    unsafe { RNG_STATE = if seed == 0 { 88172645463325252 } else { seed }; }
}

unsafe fn xorshift(state: *mut u64) -> u64 {
    let mut x = unsafe { *state };
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    unsafe { *state = x; }
    x
}

#[no_mangle]
pub extern "C" fn vyxrt_random_int(min: c_longlong, max: c_longlong) -> c_longlong {
    unsafe {
        let (mut mn, mut mx) = (min, max);
        if mn > mx {
            core::mem::swap(&mut mn, &mut mx);
        }
        let range = (mx - mn) as u64 + 1;
        let r = xorshift(&raw mut RNG_STATE);
        mn + (r % range) as c_longlong
    }
}

#[no_mangle]
pub extern "C" fn vyxrt_random_double() -> c_double {
    unsafe { xorshift(&raw mut RNG_STATE) as c_double / 0xFFFFFFFFFFFFFFFFu64 as c_double }
}

#[no_mangle]
pub extern "C" fn vyxrt_upvalue_new() -> *mut VyxUpvalue {
    Box::into_raw(Box::new(VyxUpvalue {
        closed: 0,
        value: ptr::null_mut(),
    }))
}

#[no_mangle]
pub extern "C" fn vyxrt_upvalue_get(cell: *mut VyxUpvalue) -> *mut c_void {
    if cell.is_null() {
        return ptr::null_mut();
    }
    unsafe { (*cell).value }
}

#[no_mangle]
pub extern "C" fn vyxrt_upvalue_set(cell: *mut VyxUpvalue, value: *mut c_void) {
    if cell.is_null() {
        return;
    }
    unsafe { (*cell).value = value; }
}

#[no_mangle]
pub extern "C" fn vyxrt_upvalue_close(cell: *mut VyxUpvalue) {
    if cell.is_null() {
        return;
    }
    unsafe { (*cell).closed = 1; }
}

#[no_mangle]
pub extern "C" fn vyxrt_closure_new(fn_ptr: *mut c_void, num_upvalues: c_int, cells: *mut *mut VyxUpvalue) -> *mut VyxClosure {
    let cells_buf = if num_upvalues > 0 && !cells.is_null() {
        let mut vec: Vec<*mut VyxUpvalue> = Vec::with_capacity(num_upvalues as usize);
        unsafe { vec.set_len(num_upvalues as usize); }
        for i in 0..num_upvalues as usize {
            unsafe { *vec.as_mut_ptr().add(i) = *cells.add(i); }
        }
        Box::into_raw(vec.into_boxed_slice()) as *mut *mut VyxUpvalue
    } else {
        ptr::null_mut()
    };
    Box::into_raw(Box::new(VyxClosure {
        fn_ptr,
        num_upvalues,
        cells: cells_buf,
    }))
}

#[no_mangle]
pub extern "C" fn vyxrt_closure_fn(closure: *mut VyxClosure) -> *mut c_void {
    if closure.is_null() {
        return ptr::null_mut();
    }
    unsafe { (*closure).fn_ptr }
}

#[no_mangle]
pub extern "C" fn vyxrt_closure_upvalue(closure: *mut VyxClosure, index: c_int) -> *mut c_void {
    if closure.is_null() {
        return ptr::null_mut();
    }
    unsafe {
        if index < 0 || index >= (*closure).num_upvalues {
            return ptr::null_mut();
        }
        *(*closure).cells.add(index as usize) as *mut c_void
    }
}

#[no_mangle]
pub extern "C" fn vyxrt_closure_close_all(closure: *mut VyxClosure) {
    if closure.is_null() {
        return;
    }
    unsafe {
        for i in 0..(*closure).num_upvalues {
            let cell = *(*closure).cells.add(i as usize);
            vyxrt_upvalue_close(cell);
        }
    }
}

#[no_mangle]
pub extern "C" fn vyxrt_closure_cells(closure: *mut VyxClosure) -> *mut *mut c_void {
    if closure.is_null() {
        return ptr::null_mut();
    }
    unsafe { (*closure).cells as *mut *mut c_void }
}
