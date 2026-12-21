import * as vscode from "vscode";

export class VyxEditingProvider implements vscode.OnTypeFormattingEditProvider {
    provideOnTypeFormattingEdits(
        document: vscode.TextDocument,
        position: vscode.Position,
        ch: string,
        _options: vscode.FormattingOptions,
        _token: vscode.CancellationToken
    ): vscode.ProviderResult<vscode.TextEdit[]> {
        if (document.languageId !== "vyx" || ch !== ";") return [];
        const line = document.lineAt(position.line);
        const before = line.text.slice(0, position.character);
        if (!before.endsWith(";")) return [];

        if (before.endsWith(";;")) {
            const start = new vscode.Position(position.line, position.character - 1);
            return [vscode.TextEdit.delete(new vscode.Range(start, position))];
        }

        const content = before.slice(0, -1);
        const trimmed = content.replace(/[ \t]+$/, "");
        if (trimmed.length === content.length) return [];
        const start = new vscode.Position(position.line, trimmed.length);
        const end = new vscode.Position(position.line, position.character - 1);
        return [vscode.TextEdit.delete(new vscode.Range(start, end))];
    }
}
