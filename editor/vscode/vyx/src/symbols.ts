import * as vscode from "vscode";

const fnRe = /^\s*fn\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(/gm;

export class VyxDocumentSymbolProvider implements vscode.DocumentSymbolProvider {
    provideDocumentSymbols(
        document: vscode.TextDocument,
        _token: vscode.CancellationToken
    ): vscode.ProviderResult<vscode.DocumentSymbol[]> {
        const text = document.getText();
        const symbols: vscode.DocumentSymbol[] = [];
        let match: RegExpExecArray | null;
        while ((match = fnRe.exec(text)) !== null) {
            const name = match[1];
            const start = document.positionAt(match.index);
            const endLine = document.lineAt(start.line);
            let end = endLine.range.end;
            for (let i = start.line; i < document.lineCount; i++) {
                const line = document.lineAt(i).text;
                if (line.includes("{")) {
                    end = endLine.range.end;
                    break;
                }
            }
            const rng = new vscode.Range(start, end);
            symbols.push(new vscode.DocumentSymbol(name, "function", vscode.SymbolKind.Function, rng, rng));
        }
        return symbols;
    }
}
