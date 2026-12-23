import * as vscode from "vscode";

interface VyxParameter {
    label: string;
    documentation?: string;
}

interface VyxSignature {
    label: string;
    documentation?: string;
    parameters: VyxParameter[];
}

/*
 * Signature Help: แสดง parameter hint เมื่อพิมพ์ `(` และ `,`
 * รวม built-in signatures และฟังก์ชันที่ประกาศในเอกสารปัจจุบัน
 * (parse regex จาก `fn name(param1, param2)`).
 */
export class VyxSignatureHelpProvider implements vscode.SignatureHelpProvider {
    private readonly builtins: Record<string, VyxSignature[]> = {
        print: [
            {
                label: "print(value: any)",
                parameters: [{ label: "value", documentation: "ค่าที่ต้องการพิมพ์ออกจอภาพ" }],
            },
        ],
        exit: [
            { label: "exit(code: i32)", parameters: [{ label: "code", documentation: "รหัสออกจากโปรแกรม" }] },
        ],
        len: [
            { label: "len(x: array|string)", parameters: [{ label: "x", documentation: "อาร์เรย์หรือสตริง" }] },
        ],
        strLen: [
            { label: "strLen(s: string)", parameters: [{ label: "s", documentation: "สตริงที่ต้องการหาความยาว" }] },
        ],
        strCharAt: [
            { label: "strCharAt(s: string, index: i32)", parameters: [{ label: "s", documentation: "สตริง" }, { label: "index", documentation: "ตำแหน่งอักขระ" }] },
        ],
        strSubstr: [
            {
                label: "strSubstr(s: string, start: i32, length?: i32)",
                parameters: [
                    { label: "s", documentation: "สตริงต้นทาง" },
                    { label: "start", documentation: "ตำแหน่งเริ่มต้น" },
                    { label: "length?", documentation: "ความยาว (ถ้าไม่ระบุจนจบ)" },
                ],
            },
        ],
        strContains: [
            { label: "strContains(s: string, substr: string)", parameters: [{ label: "s" }, { label: "substr" }] },
        ],
        strIndexOf: [
            { label: "strIndexOf(s: string, substr: string)", parameters: [{ label: "s" }, { label: "substr" }] },
        ],
        strSplit: [
            { label: "strSplit(s: string, sep: string)", parameters: [{ label: "s" }, { label: "sep" }] },
        ],
        newArray: [
            { label: "newArray(size: i32)", parameters: [{ label: "size", documentation: "ขนาดอาร์เรย์" }] },
        ],
        dict: [
            { label: "dict()", parameters: [] },
        ],
        map: [
            {
                label: "map(array, fn)",
                parameters: [{ label: "array", documentation: "อาร์เรย์ต้นทาง" }, { label: "fn", documentation: "ฟังก์ชันแปลงค่า" }] },
        ],
        filter: [
            {
                label: "filter(array, fn)",
                parameters: [{ label: "array", documentation: "อาร์เรย์ต้นทาง" }, { label: "fn", documentation: "ฟังก์ชันกรองค่า" }] },
        ],
        reduce: [
            {
                label: "reduce(array, fn, init)",
                parameters: [
                    { label: "array" },
                    { label: "fn" },
                    { label: "init", documentation: "ค่าเริ่มต้น" },
                ],
            },
        ],
        every: [
            { label: "every(array, fn)", parameters: [{ label: "array" }, { label: "fn" }] },
        ],
        some: [
            { label: "some(array, fn)", parameters: [{ label: "array" }, { label: "fn" }] },
        ],
        math_sqrt: [{ label: "math_sqrt(x: f64)", parameters: [{ label: "x" }] }],
        math_sin: [{ label: "math_sin(x: f64)", parameters: [{ label: "x" }] }],
        math_cos: [{ label: "math_cos(x: f64)", parameters: [{ label: "x" }] }],
        math_pow: [{ label: "math_pow(base: f64, exp: f64)", parameters: [{ label: "base" }, { label: "exp" }] }],
        math_floor: [{ label: "math_floor(x: f64)", parameters: [{ label: "x" }] }],
        math_ceil: [{ label: "math_ceil(x: f64)", parameters: [{ label: "x" }] }],
        math_abs: [{ label: "math_abs(x: f64)", parameters: [{ label: "x" }] }],
        time_now: [{ label: "time_now()", parameters: [] }],
        time_sleep_ms: [{ label: "time_sleep_ms(ms: i32)", parameters: [{ label: "ms" }] }],
        random_seed: [{ label: "random_seed(seed: i32)", parameters: [{ label: "seed" }] }],
        random_int: [{ label: "random_int(min: i32, max: i32)", parameters: [{ label: "min" }, { label: "max" }] }],
        random_double: [{ label: "random_double()", parameters: [] }],
        fs_exists: [{ label: "fs_exists(path: string)", parameters: [{ label: "path" }] }],
        fs_read_file: [{ label: "fs_read_file(path: string)", parameters: [{ label: "path" }] }],
        fs_write_file: [{ label: "fs_write_file(path: string, content: string)", parameters: [{ label: "path" }, { label: "content" }] }],
        dictGet: [{ label: "dictGet(dict, key)", parameters: [{ label: "dict" }, { label: "key" }] }],
        dictHas: [{ label: "dictHas(dict, key)", parameters: [{ label: "dict" }, { label: "key" }] }],
        dictLen: [{ label: "dictLen(dict)", parameters: [{ label: "dict" }] }],
        dictKeys: [{ label: "dictKeys(dict)", parameters: [{ label: "dict" }] }],
    };

    provideSignatureHelp(
        document: vscode.TextDocument,
        position: vscode.Position,
        _token: vscode.CancellationToken,
        _context: vscode.SignatureHelpContext
    ): vscode.ProviderResult<vscode.SignatureHelp> {
        const line = document.lineAt(position.line).text;
        const before = line.slice(0, position.character);

        /* หาตำแหน่ง '(' ล่าสุดที่ยังไม่ถูกปิดด้วย ')' */
        let depth = 0;
        let callStart = -1;
        for (let i = before.length - 1; i >= 0; i--) {
            const ch = before[i];
            if (ch === ")") depth++;
            else if (ch === "(") {
                if (depth === 0) { callStart = i; break; }
                depth--;
            }
        }
        if (callStart < 0) return undefined;

        /* ชื่อฟังก์ชันก่อน '(' */
        const fnNamePart = before.slice(0, callStart);
        const fnMatch = fnNamePart.match(/([A-Za-z_][A-Za-z0-9_]*)\s*$/);
        if (!fnMatch) return undefined;
        const fnName = fnMatch[1];

        const docSigs = this.signaturesFromDocument(document, fnName);
        const sigs = [...(this.builtins[fnName] ?? []), ...docSigs];
        if (sigs.length === 0) return undefined;

        const help = new vscode.SignatureHelp();
        help.signatures = sigs.map((s) => {
            const si = new vscode.SignatureInformation(s.label, s.documentation);
            si.parameters = s.parameters.map((p) => new vscode.ParameterInformation(p.label, p.documentation));
            return si;
        });
        help.activeSignature = 0;

        /* นับจำนวน argument ที่พิมพ์แล้วจากเนื้อหาภายใน '(' ... cursor */
        const argsText = before.slice(callStart + 1);
        const argCount = argsText.split(",").length;
        const firstSig = help.signatures[0];
        const lastParamIndex = Math.max(0, firstSig.parameters.length - 1);
        help.activeParameter = Math.min(Math.max(0, argCount - 1), lastParamIndex);

        return help;
    }

    private signaturesFromDocument(document: vscode.TextDocument, fnName: string): VyxSignature[] {
        const text = document.getText();
        const re = new RegExp(`\\bfn\\s+${fnName.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")}\\s*\\(([^)]*)\\)`, "g");
        const out: VyxSignature[] = [];
        let m: RegExpExecArray | null;
        while ((m = re.exec(text)) !== null) {
            const paramsRaw = m[1].split(",").map((p) => p.trim()).filter((p) => p.length > 0);
            const params = paramsRaw.map((p) => {
                const colon = p.lastIndexOf(":");
                if (colon < 0) return { label: p };
                return { label: p.slice(0, colon).trim(), documentation: p.slice(colon + 1).trim() };
            });
            out.push({
                label: `fn ${fnName}(${paramsRaw.join(", ")})`,
                parameters: params,
            });
        }
        return out;
    }
}