import * as vscode from "vscode";
import { VyxClient } from "./client";

export class VyxDiagnostics {
    private readonly collection = vscode.languages.createDiagnosticCollection("vyx");
    private timers = new Map<string, ReturnType<typeof setTimeout>>();

    constructor(private readonly client: VyxClient) {
        vscode.window.onDidChangeActiveTextEditor(this.checkEditor, this);
        vscode.workspace.onDidSaveTextDocument(this.checkDocument, this);
        vscode.workspace.onDidCloseTextDocument((doc) => {
            this.collection.delete(doc.uri);
            const t = this.timers.get(doc.uri.toString());
            if (t) clearTimeout(t);
        });
    }

    dispose(): void {
        this.collection.clear();
        this.collection.dispose();
        for (const t of this.timers.values()) clearTimeout(t);
        this.timers.clear();
    }

    checkEditor(): void {
        const editor = vscode.window.activeTextEditor;
        if (editor && (editor.document.languageId === "vyx" || editor.document.languageId === "vyx-pkg")) {
            this.checkDocument(editor.document);
        }
    }

    checkDocument(doc: vscode.TextDocument): void {
        if (doc.languageId !== "vyx" && doc.languageId !== "vyx-pkg") return;
        const uri = doc.uri.toString();
        const t = this.timers.get(uri);
        if (t) clearTimeout(t);
        this.timers.set(uri, setTimeout(() => {
            this.timers.delete(uri);
            this.runCheck(doc);
        }, 800));
    }

    private async runCheck(doc: vscode.TextDocument): Promise<void> {
        const file = doc.uri.fsPath;
        let result;
        try {
            result = await this.client.check(file);
        } catch {
            this.collection.set(doc.uri, []);
            return;
        }
        const diagnostics = result.diagnostics.map((d) => new vscode.Diagnostic(
            new vscode.Range(d.line, d.column, d.endLine, d.endColumn),
            d.message,
            d.severity === "error" ? vscode.DiagnosticSeverity.Error : vscode.DiagnosticSeverity.Warning
        ));
        this.collection.set(doc.uri, diagnostics);
    }
}
