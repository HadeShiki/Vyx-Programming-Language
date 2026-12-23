import * as vscode from "vscode";
import { VYX_KEYWORDS, VYX_TYPES, VyxBuiltin } from "../types";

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
    "reduce",
    "every",
    "some"
];

const SNIPPETS: Record<string, string> = {
    fn: "fn ${1:name}(${2}) {\n    $0\n}",
    let: "let ${1:name} = ${2:value};",
    const: "const ${1:name} = ${2:value};",
    import: "import \"${1:path.vyx}\";",
    return: "return ${1:value};",
    if: "if (${1:condition}) {\n    $0\n}",
    else: "else {\n    $0\n}",
    while: "while (${1:condition}) {\n    $0\n}",
    for: "for (let ${1:i} = 0; ${1:i} < ${2:count}; ${1:i} += 1) {\n    $0\n}",
    do: "do {\n    $0\n} while (${1:condition});",
    try: "try {\n    $0\n} catch {\n    ${1:error}\n}",
    struct: "struct ${1:Name} {\n    ${2:field}: ${3:i32}\n};",
    enum: "enum ${1:Name} {\n    ${2:First},\n    ${3:Second}\n};",
    print: "print(${1:value});",
    exit: "exit(${1:0});"
};

function snippetItem(label: string, body: string, detail: string): vscode.CompletionItem {
    const item = new vscode.CompletionItem(label, vscode.CompletionItemKind.Snippet);
    item.insertText = new vscode.SnippetString(body);
    item.detail = detail;
    item.sortText = "0_" + label;
    return item;
}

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
            if (!kw.startsWith(word)) continue;
            const body = SNIPPETS[kw];
            if (body) {
                items.push(snippetItem(kw, body, "vyx snippet"));
            } else {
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
            if (!b.startsWith(word)) continue;
            const body = SNIPPETS[b];
            if (body) {
                items.push(snippetItem(b, body, "vyx builtin snippet"));
            } else {
                const item = new vscode.CompletionItem(b, vscode.CompletionItemKind.Function);
                item.insertText = b;
                item.detail = "vyx builtin";
                items.push(item);
            }
        }
        return items;
    }
}