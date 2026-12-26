import * as vscode from "vscode";

/*
 * Shared output channel for all Vyx command output (run, build, disasm, stats, repl).
 * Reuses a single channel named "Vyx Output" so output isn't scattered across tabs.
 */
export class VyxOutputChannel {
    private channel: vscode.OutputChannel | null = null;

    get name(): string {
        return this.channel ? this.channel.name : "Vyx Output";
    }

    private ensure(): vscode.OutputChannel {
        if (!this.channel) {
            this.channel = vscode.window.createOutputChannel("Vyx Output");
        }
        return this.channel;
    }

    append(text: string): void {
        this.ensure().append(text);
    }

    appendLine(text: string): void {
        this.ensure().appendLine(text);
    }

    show(preserveFocus?: boolean): void {
        this.ensure().show(preserveFocus);
    }

    clear(): void {
        this.ensure().clear();
    }

    dispose(): void {
        if (this.channel) {
            this.channel.dispose();
            this.channel = null;
        }
    }
}

export const vyxOutput = new VyxOutputChannel();
