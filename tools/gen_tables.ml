let block_sizes = [16; 32; 48; 64; 96; 128; 192; 256; 384; 512; 768; 1024; 1536; 2048; 3072; 4096]

let rec gcd a b = if b = 0 then a else gcd b (a mod b)
let lcm a b = a / gcd a b * b
let chunk_size = List.fold_left lcm 1 block_sizes * 4
let max_small = List.fold_left max 0 block_sizes

let size_class_for size =
  let rec find index = function
    | [] -> List.length block_sizes
    | block :: rest -> if size <= block then index else find (index + 1) rest
  in
  find 0 block_sizes

let string_of_class_table () =
  let entries =
    List.init (max_small + 1) (fun size -> string_of_int (size_class_for size))
  in
  let rec rows acc line count = function
    | [] ->
        let acc = if line = "" then acc else line :: acc in
        List.rev acc
    | value :: rest ->
        let line = if line = "" then value else line ^ ", " ^ value in
        let count = count + 1 in
        if count = 16 then rows (line :: acc) "" 0 rest
        else rows acc line count rest
  in
  String.concat ",\n    " (rows [] "" 0 entries)

let write_file path content =
  let channel = open_out_bin path in
  output_string channel content;
  close_out channel

let gc_layout_header () =
  Printf.sprintf
    {|#pragma once

#include <cstddef>
#include <cstdint>

namespace vyx::generated {

inline constexpr std::size_t kChunkSize = %d;
inline constexpr std::size_t kClassCount = %d;
inline constexpr std::uint8_t kLargeClass = %d;
inline constexpr std::size_t kMaxSmallSize = %d;
inline constexpr std::size_t kBlockSizes[] = {%s};
inline constexpr std::uint8_t kSizeClassLookup[%d] = {
    %s
};

}
|}
    chunk_size (List.length block_sizes) (List.length block_sizes) max_small
    (String.concat ", " (List.map string_of_int block_sizes))
    (max_small + 1) (string_of_class_table ())

let ir_opcodes =
  [ "const"; "load"; "store"; "add"; "sub"; "mul"; "div"; "mod"; "neg"; "not";
    "eq"; "ne"; "lt"; "gt"; "le"; "ge"; "and"; "or"; "newarray"; "arrayget";
    "arrayset"; "arraylen"; "arrayslice"; "getfield"; "setfield"; "jmp"; "jfalse";
    "jtrue"; "call"; "print"; "readline"; "readint"; "readdouble"; "strlen";
    "strcharat"; "strsubstr"; "strcontains"; "strindexof"; "strsplit"; "dictnew";
    "dictget"; "dictset"; "dicthas"; "dictlen"; "dictkeys"; "pushhandler";
    "pophandler"; "loaderror"; "exit"; "readfile"; "writefile"; "move"; "ret";
    "closure"; "getupvalue"; "setupvalue"; "closeupvalue"; "callclosure" ]

let vm_opcodes =
  [ 1, "const"; 2, "push"; 3, "load"; 4, "store"; 5, "add"; 6, "sub"; 7, "mul";
    8, "div"; 9, "mod"; 10, "neg"; 11, "not"; 12, "eq"; 13, "ne"; 14, "lt";
    15, "gt"; 16, "le"; 17, "ge"; 18, "and"; 19, "or"; 20, "newarr";
    21, "aget"; 22, "aset"; 23, "alen"; 24, "getf"; 25, "setf"; 26, "jmp";
    27, "jf"; 28, "jt"; 29, "call"; 30, "print"; 31, "ret"; 32, "halt";
    33, "readline"; 34, "readint"; 35, "readdouble"; 36, "strlen";
    37, "strcharat"; 38, "strsubstr"; 39, "strcontains"; 40, "strindexof";
    41, "strsplit"; 42, "aslice"; 43, "move"; 44, "dictnew"; 45, "dictget";
    46, "dictset"; 47, "dicthas"; 48, "dictlen"; 49, "dictkeys";
    50, "pushhandler"; 51, "pophandler"; 52, "loaderror"; 53, "exit";
    54, "readfile"; 55, "writefile"; 60, "closure"; 61, "getupvalue";
    62, "setupvalue"; 63, "closeupvalue"; 64, "callclosure"; 65, "callnative";
    74, "breakpoint" ]

let opcode_names_header () =
  let quote name = Printf.sprintf "\"%s\"" name in
  let ir_lines =
    List.map (fun name -> "    " ^ quote name ^ ",") ir_opcodes |> String.concat "\n"
  in
  let vm_count = 75 in
  let vm_table = Array.make vm_count "?" in
  List.iter (fun (code, name) -> vm_table.(code) <- name) vm_opcodes;
  let vm_lines =
    Array.to_list vm_table
    |> List.map (fun name -> "    " ^ quote name ^ ",")
    |> String.concat "\n"
  in
  Printf.sprintf
    {|#pragma once

#include <cstddef>

namespace vyx::generated {

inline constexpr const char* kIrOpcodeNames[] = {
%s
};

inline constexpr const char* kVmOpcodeNames[] = {
%s
};

}
|}
    ir_lines vm_lines

let () =
  let root = if Array.length Sys.argv > 1 then Sys.argv.(1) else "." in
  write_file (Filename.concat root "src/runtime/gc_layout.generated.hpp") (gc_layout_header ());
  write_file (Filename.concat root "src/vm/include/vyx/vm/opcode_names.generated.hpp") (opcode_names_header ())
