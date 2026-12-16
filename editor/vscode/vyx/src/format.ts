import * as vscode from "vscode";
import { VyxClient } from "./client";

export class VyxDocumentFormatProvider implements vscode.DocumentFormattingEditProvider {
    constructor(private readonly client: VyxClient) {}

    provideDocumentFormattingEdits(
        document: vscode.TextDocument,
        _options: vscode.FormattingOptions,
        _token: vscode.CancellationToken
    ): vscode.ProviderResult<vscode.TextEdit[]> {
        if (document.languageId !== "vyx") return [];
        const file = document.uri.fsPath;
        return this.client.format(file).then((result) => {
            if (!result.ok || result.formatted === null) return [];
            const original = document.getText();
            if (result.formatted === original) return [];
            return [vscode.TextEdit.replace(document.validateRange(new vscode.Range(0, 0, document.lineCount, 0)), result.formatted)];
        });
    }
}
