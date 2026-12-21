// Vyx language type declarations for editor tooling
// These mirror the frontend AST so VS Code features (hover, completion, diagnostics) can be built on a shared shape later

export type VyxTokenKind =
  | "End"
  | "Identifier"
  | "IntLiteral"
  | "FloatLiteral"
  | "StringLiteral"
  | "Let"
  | "Fn"
  | "Import"
  | "Return"
  | "If"
  | "Else"
  | "While"
  | "For"
  | "Break"
  | "Continue"
  | "True"
  | "False"
  | "Nil"
  | "LParen"
  | "RParen"
  | "LBrace"
  | "RBrace"
  | "Lbracket"
  | "Rbracket"
  | "Semi"
  | "Comma"
  | "Colon"
  | "Equal"
  | "EqualEqual"
  | "Bang"
  | "BangEqual"
  | "Lt"
  | "Gt"
  | "LtEqual"
  | "GtEqual"
  | "Plus"
  | "Minus"
  | "Star"
  | "Slash"
  | "Percent"
  | "Bang"
  | "AndAnd"
  | "OrOr"
  | "Dot";

export interface VyxSourceLocation {
    line: number;
    column: number;
    offset: number;
}

export interface VyxType {
    kind:
      | "Nil"
      | "Bool"
      | "Int"
      | "Float"
      | "String"
      | "Array"
      | "Dict"
      | "Struct"
      | "Fn"
      | "Unknown"
      | "Void";
    name?: string;
}

export interface VyxParameter {
    name: string;
    type?: VyxType;
    location: VyxSourceLocation;
}

export interface VyxFunctionDecl {
    name: string;
    location: VyxSourceLocation;
    parameters: VyxParameter[];
    returnAnnotation?: VyxType;
    index: number;
    maxSlots: number;
}

export interface VyxDiagnostic {
    message: string;
    location: VyxSourceLocation;
    severity: "error" | "warning" | "info";
}

export interface VyxCompileResult {
    ok: boolean;
    diagnostics: VyxDiagnostic[];
    bytecode?: string; // base64 or hex of the .vxx bundle
}

export type VyxBuiltin =
  | "print"
  | "exit"
  | "newArray"
  | "readFile"
  | "writeFile"
  | "readLine"
  | "readInt"
  | "readDouble"
  | "len"
  | "strLen"
  | "strCharAt"
  | "strSubstr"
  | "strContains"
  | "strIndexOf"
  | "strSplit"
  | "dict"
  | "dictGet"
  | "dictHas"
  | "dictLen"
  | "dictKeys"
  | "map"
  | "filter"
  | "reduce"
  | "every"
  | "some";

export const VYX_KEYWORDS: readonly string[] = [
    "let",
    "const",
    "fn",
    "import",
    "return",
    "if",
    "else",
    "while",
    "for",
    "do",
    "enum",
    "struct",
    "try",
    "catch",
    "break",
    "continue",
    "nil",
    "true",
    "false"
];

export const VYX_TYPES: readonly string[] = [
    "i32",
    "i64",
    "f32",
    "f64",
    "bool",
    "string",
    "array",
    "dict",
    "void",
    "auto"
];
