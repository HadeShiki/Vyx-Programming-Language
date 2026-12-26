import * as vscode from "vscode";

/*
 * CodeLens: shows "Run" link above each `fn` and `main` entry point,
 * so you can execute a single function without opening the command palette.
 */
export class VyxCodeLensProvider implements vscode.CodeLensProvider {
    private onDidChangeEmitter = new vscode.EventEmitter<void>();
    readonly onDidChangeCodeLenses = this.onDidChangeEmitter.event;

    provideCodeLenses(
        document: vscode.TextDocument,
        _token: vscode.CancellationToken
    ): vscode.ProviderResult<vscode.CodeLens[]> {
        if (document.languageId !== "vyx") return [];
        const text = document.getText();
        const lenses: vscode.CodeLens[] = [];

        // fn name( ... -> "Vyx: Run fn name" (skip main; handled below)
        const fnRe = /\bfn\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(/g;
        let m: RegExpExecArray | null;
        while ((m = fnRe.exec(text)) !== null) {
            if (m[1] === "main") continue;
            const start = document.positionAt(m.index);
            const line = start.line;
            const range = new vscode.Range(line, 0, line, document.lineAt(line).text.length);
            lenses.push(new vscode.CodeLens(range, {
                title: `Run ${m[1]}`,
                command: "vyx.runFile",
                tooltip: `Run current file (${m[1]})`
            }));
        }

        // main entry point marker
        const mainRe = /\bfn\s+main\s*\(/g;
        while ((m = mainRe.exec(text)) !== null) {
            const start = document.positionAt(m.index);
            const line = start.line;
            const range = new vscode.Range(line, 0, line, document.lineAt(line).text.length);
            lenses.push(new vscode.CodeLens(range, {
                title: "Run main",
                command: "vyx.runFile",
                tooltip: "Run current file entry point"
            }));
        }

        return lenses;
    }

    dispose(): void {
        this.onDidChangeEmitter.dispose();
    }
}
