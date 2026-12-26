import * as vscode from "vscode";
import { VYX_KEYWORDS, VYX_TYPES } from "./types";

const BUILTINS: readonly string[] = [
    "print",
    "newArray",
    "len",
    "strCharAt",
    "strSubstr",
    "strContains",
    "strIndexOf",
    "strSplit",
    "math_sqrt",
    "math_sin",
    "math_cos",
    "math_pow",
    "math_floor",
    "math_ceil",
    "math_abs",
    "time_now",
    "time_sleep_ms",
    "random_seed",
    "random_int",
    "random_double",
    "fs_exists",
    "fs_list_dir",
    "fs_read_file",
    "fs_write_file",
    "fs_remove",
    "gc_unlock",
    "gc_lock",
    "gc_is_unlocked",
    "gc_collect",
    "gc_collect_force",
    "gc_verify",
    "gc_alloc_raw",
    "gc_free_raw",
    "gfx_create",
    "gfx_begin_frame",
    "gfx_clear",
    "gfx_end_frame",
    "gfx_last_error",
    "gfx_camera",
    "gfx_camera_look_at",
    "gfx_mesh_create",
    "gfx_mesh_cube",
    "gfx_material_lit",
    "gfx_draw",
    "gfx_rect",
    "gfx_line",
    "gfx_tri",
    "gfx_cube",
    "gfx_shape",
    "gfx_circle",
    "gfx_ring",
    "gfx_backend",
    "gfx_width",
    "gfx_height",
    "gfx_save_bmp",
    "gfx_should_close",
    "gfx_destroy"
];

// Semantic token type index (must match package.json legend order)
const TOKEN_TYPES: Record<string, number> = {
    function: 0,
    method: 1,
    struct: 2,
    enum: 3,
    class: 4,
    interface: 5,
    type: 6,
    typeParameter: 7,
    parameter: 8,
    variable: 9,
    enumMember: 10,
    keyword: 11,
    comment: 12,
    string: 13,
    number: 14,
    operator: 15,
    decorator: 16,
    namespace: 17,
    macro: 18,
    property: 19
};

const TOKEN_MODIFIERS: Record<string, number> = {
    declaration: 0,
    documentation: 1,
    readonly: 2,
    static: 3,
    abstract: 4,
    async: 5,
    deprecated: 6,
    modification: 7,
    defaultLibrary: 8
};

interface Token {
    line: number;
    char: number;
    length: number;
    typeIndex: number;
    modifierBitset: number;
}

export class VyxSemanticTokensProvider implements vscode.DocumentSemanticTokensProvider {
    private readonly legend = new vscode.SemanticTokensLegend(
        Object.keys(TOKEN_TYPES),
        Object.keys(TOKEN_MODIFIERS)
    );

    getLegend(): vscode.SemanticTokensLegend {
        return this.legend;
    }

    provideDocumentSemanticTokens(
        document: vscode.TextDocument,
        _token: vscode.CancellationToken
    ): vscode.ProviderResult<vscode.SemanticTokens> {
        const text = document.getText();
        const tokens: Token[] = [];

        const add = (start: number, length: number, typeIndex: number, modifierBitset = 0) => {
            const pos = document.positionAt(start);
            tokens.push({
                line: pos.line,
                char: pos.character,
                length,
                typeIndex,
                modifierBitset
            });
        };

        // Keywords
        for (const kw of VYX_KEYWORDS) {
            const re = new RegExp(`\\b${kw.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")}\\b`, "g");
            let m: RegExpExecArray | null;
            while ((m = re.exec(text)) !== null) {
                add(m.index, m[0].length, TOKEN_TYPES.keyword);
            }
        }

        // Attributes #[...] ![...]
        const attrRe = /[!]?\[[^\]]*\]/g;
        let m: RegExpExecArray | null;
        while ((m = attrRe.exec(text)) !== null) {
            add(m.index, m[0].length, TOKEN_TYPES.decorator);
        }

        // Types
        for (const ty of VYX_TYPES) {
            const re = new RegExp(`\\b${ty.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")}\\b`, "g");
            while ((m = re.exec(text)) !== null) {
                add(m.index, m[0].length, TOKEN_TYPES.type);
            }
        }

        // Builtins (only when followed by '(')
        for (const b of BUILTINS) {
            const re = new RegExp(`\\b${b.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")}\\b(?=\\s*\\()`, "g");
            while ((m = re.exec(text)) !== null) {
                add(m.index, m[0].length, TOKEN_TYPES.function, TOKEN_MODIFIERS.defaultLibrary);
            }
        }

        // fn declarations
        const fnRe = /\bfn\s+([A-Za-z_][A-Za-z0-9_]*)/g;
        while ((m = fnRe.exec(text)) !== null) {
            const nameStart = m.index + m[0].length - m[1].length;
            add(nameStart, m[1].length, TOKEN_TYPES.function, TOKEN_MODIFIERS.declaration);
        }

        // struct / enum declarations
        const declRe = /\b(struct|enum)\s+([A-Za-z_][A-Za-z0-9_]*)/g;
        while ((m = declRe.exec(text)) !== null) {
            const typeIndex = m[1] === "struct" ? TOKEN_TYPES.struct : TOKEN_TYPES.enum;
            const nameStart = m.index + m[0].length - m[2].length;
            add(nameStart, m[2].length, typeIndex, TOKEN_MODIFIERS.declaration);
        }

        // let / const variable declarations
        const varRe = /\b(let|const)\s+([A-Za-z_][A-Za-z0-9_]*)/g;
        while ((m = varRe.exec(text)) !== null) {
            const nameStart = m.index + m[0].length - m[2].length;
            add(nameStart, m[2].length, TOKEN_TYPES.variable, TOKEN_MODIFIERS.declaration);
        }

        // Function parameters inside parentheses
        const paramRe = /\(([^)]*)\)/g;
        while ((m = paramRe.exec(text)) !== null) {
            const args = m[1].split(",");
            let offset = m.index + 1;
            for (const arg of args) {
                const trimmed = arg.trim();
                const nameMatch = /([A-Za-z_][A-Za-z0-9_]*)/.exec(trimmed);
                if (nameMatch) {
                    const nameStart = offset + trimmed.indexOf(nameMatch[1]);
                    add(nameStart, nameMatch[1].length, TOKEN_TYPES.parameter);
                }
                offset += trimmed.length + 1;
            }
        }

        // String literals
        const strRe = /"(?:[^"\\]|\\.)*"/g;
        while ((m = strRe.exec(text)) !== null) {
            add(m.index, m[0].length, TOKEN_TYPES.string);
        }

        // Char literals
        const charRe = /'(?:[^'\\]|\\.)*'/g;
        while ((m = strRe.exec(text)) !== null) {
            add(m.index, m[0].length, TOKEN_TYPES.string);
        }

        // Numbers
        const numRe = /\b\d+(?:\.\d+)?\b/g;
        while ((m = numRe.exec(text)) !== null) {
            add(m.index, m[0].length, TOKEN_TYPES.number);
        }

        // Comments
        const commentRe = /\/\/[^\n\r]*/g;
        while ((m = commentRe.exec(text)) !== null) {
            add(m.index, m[0].length, TOKEN_TYPES.comment);
        }
        const blockCommentRe = /\/\*[\s\S]*?\*\//g;
        while ((m = blockCommentRe.exec(text)) !== null) {
            add(m.index, m[0].length, TOKEN_TYPES.comment);
        }

        // Operators
        const opRe = /===|==|!=|<=|>=|&&|\|\||\+=|-=|\*=|\/=|%=|=|\+|-|\*|\/|%|!|<|>|->/g;
        while ((m = opRe.exec(text)) !== null) {
            add(m.index, m[0].length, TOKEN_TYPES.operator);
        }

        // Semantic tokens must be sorted by (line, character) before delta encoding.
        tokens.sort((a, b) => (a.line !== b.line ? a.line - b.line : a.char - b.char));

        const data: number[] = [];
        let prevLine = 0;
        let prevChar = 0;
        for (const t of tokens) {
            const deltaLine = t.line - prevLine;
            const deltaStart = deltaLine === 0 ? t.char - prevChar : t.char;
            data.push(deltaLine, deltaStart, t.length, t.typeIndex, t.modifierBitset);
            prevLine = t.line;
            prevChar = t.char;
        }

        return new vscode.SemanticTokens(Uint32Array.from(data));
    }
}