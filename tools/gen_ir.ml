type opcode = {
  name : string;
  pure : bool;
  writes_dst : bool;
  foldable : bool;
  reads_src1 : bool;
  reads_src2 : bool;
  reads_dst : bool;
  reads_args : bool;
  jump : bool;
  conditional : bool;
  handler : bool;
  terminator : bool;
}

let make ?(pure = false) ?(writes_dst = false) ?(foldable = false)
    ?(src1 = false) ?(src2 = false) ?(dst = false) ?(args = false)
    ?(jump = false) ?(conditional = false) ?(handler = false)
    ?(terminator = false) name =
  {
    name;
    pure;
    writes_dst = pure || writes_dst;
    foldable;
    reads_src1 = src1;
    reads_src2 = src2;
    reads_dst = dst;
    reads_args = args;
    jump;
    conditional;
    handler;
    terminator;
  }

let opcodes =
  [
    make ~pure:true "const";
    make ~pure:true "load";
    make ~src1:true "store";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "add";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "sub";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "mul";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "div";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "mod";
    make ~pure:true ~foldable:true ~src1:true "neg";
    make ~pure:true ~foldable:true ~src1:true "not";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "eq";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "ne";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "lt";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "gt";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "le";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "ge";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "and";
    make ~pure:true ~foldable:true ~src1:true ~src2:true "or";
    make ~pure:true ~src1:true "newarray";
    make ~pure:true ~src1:true ~src2:true "arrayget";
    make ~src1:true ~src2:true ~dst:true "arrayset";
    make ~pure:true ~src1:true ~src2:true "arraylen";
    make ~pure:true ~src1:true ~src2:true "arrayslice";
    make ~pure:true ~src1:true "getfield";
    make ~src1:true ~src2:true ~dst:true "setfield";
    make ~jump:true "jmp";
    make ~conditional:true ~src1:true "jfalse";
    make ~conditional:true ~src1:true "jtrue";
    make ~writes_dst:true ~args:true "call";
    make ~src1:true "print";
    make ~writes_dst:true "readline";
    make ~writes_dst:true "readint";
    make ~writes_dst:true "readdouble";
    make ~writes_dst:true ~src1:true "strlen";
    make ~writes_dst:true ~src1:true ~src2:true "strcharat";
    make ~writes_dst:true ~args:true "strsubstr";
    make ~writes_dst:true ~src1:true ~src2:true "strcontains";
    make ~writes_dst:true ~src1:true ~src2:true "strindexof";
    make ~writes_dst:true ~src1:true ~src2:true "strsplit";
    make ~pure:true "dictnew";
    make ~pure:true ~src1:true ~src2:true "dictget";
    make ~writes_dst:true ~src1:true ~src2:true ~dst:true "dictset";
    make ~pure:true ~src1:true ~src2:true "dicthas";
    make ~pure:true ~src1:true "dictlen";
    make ~pure:true ~src1:true "dictkeys";
    make ~handler:true "pushhandler";
    make "pophandler";
    make ~pure:true "loaderror";
    make ~src1:true "exit";
    make ~pure:true ~src1:true "readfile";
    make ~writes_dst:true ~src1:true ~src2:true "writefile";
    make ~pure:true ~src1:true "move";
    make ~src1:true ~terminator:true "ret";
    make ~writes_dst:true "closure";
    make ~pure:true "getupvalue";
    make ~src2:true "setupvalue";
    make "closeupvalue";
    make ~writes_dst:true ~src1:true ~args:true "callclosure";
    make ~writes_dst:true ~args:true "callnative";
    make ~pure:true ~src1:true "newstruct";
  ]

let bool_text value = if value then "true" else "false"

let flag_values op =
  [
    op.pure;
    op.writes_dst;
    op.foldable;
    op.reads_src1;
    op.reads_src2;
    op.reads_dst;
    op.reads_args;
    op.jump;
    op.conditional;
    op.handler;
    op.terminator;
  ]

let emit_row op =
  let flags = String.concat ", " (List.map bool_text (flag_values op)) in
  Printf.sprintf "    {%s}, /* %s */" flags op.name

let meta_header () =
  let rows = String.concat "\n" (List.map emit_row opcodes) in
  Printf.sprintf
    {|#pragma once

#include <cstddef>

namespace vyx::generated {

struct IrOpcodeMeta {
    bool pure;
    bool writesDst;
    bool foldable;
    bool readsSrc1;
    bool readsSrc2;
    bool readsDst;
    bool readsArgs;
    bool unconditionalJump;
    bool conditionalBranch;
    bool handler;
    bool terminator;
};

inline constexpr IrOpcodeMeta kIrOpcodeMeta[] = {
%s
};

inline constexpr std::size_t kIrOpcodeMetaCount =
    sizeof(kIrOpcodeMeta) / sizeof(kIrOpcodeMeta[0]);

}
|}
    rows

let write_file path content =
  let channel = open_out_bin path in
  output_string channel content;
  close_out channel

let () =
  let root = if Array.length Sys.argv > 1 then Sys.argv.(1) else "." in
  write_file (Filename.concat root "src/ir/include/vyx/ir/opcode_meta.generated.hpp")
    (meta_header ())
