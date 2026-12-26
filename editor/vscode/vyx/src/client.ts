import * as cp from "child_process";
import * as fs from "fs";
import * as path from "path";
import { vyxOutput } from "./output";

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
const SELFHOST_CANDIDATES = [
    "build/release/vyx.exe",
    "build/release/vyx",
    "build/debug/vyx.exe",
    "build/debug/vyx",
    "./vyx.exe",
    "./vyx"
];

const locatedErrorRe = /^error:\s+(.*?):(\d+):(\d+):\s+(.*)$/s;

export class VyxClient {
    private readonly configuredBin: string;
    private readonly selfhostBin: string;
    private resolvedBin: string | null = null;

    constructor(configuredBin?: string, selfhostBin?: string) {
        this.configuredBin = configuredBin ?? VYX_BIN_DEFAULT;
        this.selfhostBin = selfhostBin ?? "";
    }

    /**
     * Resolve the effective vyx binary: selfhostBin > configuredBin > default.
     * Caches the first working binary found.
     */
    async resolveBin(): Promise<string> {
        if (this.resolvedBin) return this.resolvedBin;

        const candidates: string[] = [];
        if (this.selfhostBin) candidates.push(this.selfhostBin);
        candidates.push(this.configuredBin);
        candidates.push(...SELFHOST_CANDIDATES);

        for (const bin of candidates) {
            if (!bin) continue;
            try {
                const { code } = await this.runVersion(bin);
                if (code === 0) {
                    this.resolvedBin = bin;
                    return bin;
                }
            } catch {
                // binary not found or not executable, try next
            }
        }

        this.resolvedBin = this.configuredBin;
        return this.configuredBin;
    }

    private async runVersion(bin: string): Promise<{ code: number }> {
        return new Promise((resolve) => {
            cp.execFile(bin, ["--version"], { encoding: "utf8", timeout: 3000 }, (error) => {
                resolve({ code: error ? (error.code as number) : 0 });
            });
        });
    }

    private run(args: string[]): Promise<{ code: number; stdout: string; stderr: string }> {
        return new Promise(async (resolve, reject) => {
            const bin = await this.resolveBin();
            cp.execFile(bin, args, { encoding: "utf8" }, (error: Error | null, stdout: string, stderr: string) => {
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

    async buildSelfhost(out?: string): Promise<{ ok: boolean; output: string | null; stderr: string }> {
        const outPath = out || this.selfhostBin || path.join("build", "release", "vyx");
        const args = ["build", "src/main.cpp", "-o", outPath];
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

    async runFile(file: string): Promise<{ code: number; stdout: string; stderr: string }> {
        return this.run(["run", file]);
    }

    log(message: string): void {
        vyxOutput.appendLine(message);
    }
}
