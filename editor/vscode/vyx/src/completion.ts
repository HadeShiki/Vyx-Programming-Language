import * as vscode from "vscode";
import { VYX_KEYWORDS, VYX_TYPES, VyxBuiltin } from "./types";

const BUILTINS: readonly VyxBuiltin[] = [
    "print",
    "exit",
    "newArray",
    "readFile",
    "writeFile",
    "readLine",
    "readInt",
    "readDouble",
    "len",
    "strLen",
    "strCharAt",
    "strSubstr",
    "strContains",
    "strIndexOf",
    "strSplit",
    "dict",
    "dictGet",
    "dictHas",
    "dictLen",
    "dictKeys",
    "map",
    "filter",
    "reduce"
];

export class VyxCompletionProvider implements vscode.CompletionItemProvider {
    provideCompletionItems(
        document: vscode.TextDocument,
        position: vscode.Position,
        _token: vscode.CancellationToken,
        _context: vscode.CompletionContext
    ): vscode.ProviderResult<vscode.CompletionItem[]> {
        const line = document.lineAt(position.line).text;
        const before = line.slice(0, position.character);
        const wordStart = before.search(/[a-zA-Z_$][a-zA-Z0-9_$]*$/);
        const word = wordStart >= 0 ? before.slice(wordStart) : "";

        const items: vscode.CompletionItem[] = [];

        for (const kw of VYX_KEYWORDS) {
            if (kw.startsWith(word)) {
                const item = new vscode.CompletionItem(kw, vscode.CompletionItemKind.Keyword);
                item.insertText = kw;
                items.push(item);
            }
        }
        for (const ty of VYX_TYPES) {
            if (ty.startsWith(word)) {
                const item = new vscode.CompletionItem(ty, vscode.CompletionItemKind.TypeParameter);
                item.insertText = ty;
                items.push(item);
            }
        }
        for (const b of BUILTINS) {
            if (b.startsWith(word)) {
                const item = new vscode.CompletionItem(b, vscode.CompletionItemKind.Function);
                item.insertText = b;
                item.detail = "vyx builtin";
                items.push(item);
            }
        }
        return items;
    }
}
