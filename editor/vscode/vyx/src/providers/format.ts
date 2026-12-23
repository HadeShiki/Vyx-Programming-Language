import * as vscode from "vscode";
import { VyxClient } from "../client";

export class VyxDocumentFormatProvider implements vscode.DocumentFormattingEditProvider {
    constructor(private readonly client: VyxClient) {}

    async provideDocumentFormattingEdits(
        document: vscode.TextDocument,
        _options: vscode.FormattingOptions,
        _token: vscode.CancellationToken
    ): Promise<vscode.TextEdit[]> {
        const file = document.uri.fsPath;
        const res = await this.client.format(file);
        if (!res.ok || !res.formatted) return [];

        const full = new vscode.Range(
            0, 0,
            document.lineCount,
            document.lineAt(document.lineCount - 1).text.length
        );
        return [new vscode.TextEdit(full, res.formatted)];
    }
}