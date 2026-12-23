import * as cp from "child_process";
import * as fs from "fs";

export interface VyxDiagnostic {
    file: string;
    line: number;
    column: number;
    endLine: number;
    endColumn: number;
    message: string;
    severity: "error" | "warning";
}

export interface VyxCheckResult {
    ok: boolean;
    diagnostics: VyxDiagnostic[];
    stderr: string;
}

export interface VyxFormatResult {
    ok: boolean;
    formatted: string | null;
    stderr: string;
}

export interface VyxBuildResult {
    ok: boolean;
    output: string | null;
    stderr: string;
}

const VYX_BIN_DEFAULT = "vyx";

const locatedErrorRe = /^error:\s+(.*?):(\d+):(\d+):\s+(.*)$/s;

export class VyxClient {
    private readonly bin: string;

    constructor(bin?: string) {
        this.bin = bin ?? VYX_BIN_DEFAULT;
    }

    private run(args: string[]): Promise<{ code: number; stdout: string; stderr: string }> {
        return new Promise((resolve, reject) => {
            cp.execFile(this.bin, args, { encoding: "utf8" }, (error: Error | null, stdout: string, stderr: string) => {
                if (error && !("code" in error)) {
                    reject(error);
                    return;
                }
                const code = error ? (error.code as number) : 0;
                resolve({ code, stdout, stderr });
            });
        });
    }

    async check(file: string): Promise<VyxCheckResult> {
        const res = await this.run(["check", file]);
        const diagnostics: VyxDiagnostic[] = [];
        for (const rawLine of res.stderr.split(/\r?\n/)) {
            const m = locatedErrorRe.exec(rawLine);
            if (!m) continue;
            const [, f, lineStr, colStr, msg] = m;
            const line = parseInt(lineStr, 10) - 1;
            const col = parseInt(colStr, 10) - 1;
            diagnostics.push({
                file: f,
                line: Math.max(0, line),
                column: Math.max(0, col),
                endLine: Math.max(0, line),
                endColumn: Math.max(0, col) + 1,
                message: msg,
                severity: "error"
            });
        }
        return { ok: res.code === 0 && diagnostics.length === 0, diagnostics, stderr: res.stderr };
    }

    async format(file: string): Promise<VyxFormatResult> {
        const res = await this.run(["fmt", file]);
        if (res.code !== 0) return { ok: false, formatted: null, stderr: res.stderr };
        let formatted: string;
        try {
            formatted = fs.readFileSync(file, "utf8");
        } catch {
            return { ok: false, formatted: null, stderr: res.stderr };
        }
        return { ok: true, formatted, stderr: res.stderr };
    }

    async build(file: string, output?: string): Promise<VyxBuildResult> {
        const args = output ? ["build", file, "-o", output] : ["build", file];
        const res = await this.run(args);
        return { ok: res.code === 0, output: res.stdout.trim() || null, stderr: res.stderr };
    }

    async disasm(file: string): Promise<{ code: number; stdout: string; stderr: string }> {
        return this.run(["disasm", file]);
    }

    async stats(file: string): Promise<{ code: number; stdout: string; stderr: string }> {
        return this.run(["stats", file]);
    }

    async emitLlvm(file: string, output?: string): Promise<{ code: number; stdout: string; stderr: string }> {
        const args = output ? ["--emit-llvm", file, "-o", output] : ["--emit-llvm", file];
        return this.run(args);
    }
}
