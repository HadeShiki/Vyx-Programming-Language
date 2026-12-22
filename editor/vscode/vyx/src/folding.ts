import * as vscode from "vscode";

interface OpenBrace {
    line: number;
}

/*
 * Folds every braced block whose opening and closing braces are on
 * different lines: function bodies, structs, enums, and control-flow
 * blocks (if/else, while, for, do, try/catch, loop, switch/match, type).
 * Strings and comments are ignored so braces inside them never open a
 * fold.
 */
export class VyxFoldingRangeProvider implements vscode.FoldingRangeProvider {
    provideFoldingRanges(
        document: vscode.TextDocument,
        _token: vscode.CancellationToken
    ): vscode.ProviderResult<vscode.FoldingRange[]> {
        const text = document.getText();
        const ranges: vscode.FoldingRange[] = [];
        const stack: OpenBrace[] = [];
        let line = 0;
        let i = 0;
        let inBlockComment = false;
        let inString = false;

        while (i < text.length) {
            const ch = text[i];
            const next = text[i + 1];

            if (inBlockComment) {
                if (ch === "*" && next === "/") {
                    inBlockComment = false;
                    i += 2;
                } else {
                    if (ch === "\n") line++;
                    i++;
                }
                continue;
            }

            if (inString) {
                if (ch === "\\") {
                    i += 2;
                } else {
                    if (ch === '"') inString = false;
                    else if (ch === "\n") {
                        inString = false;
                        line++;
                    }
                    i++;
                }
                continue;
            }

            if (ch === "/" && next === "/") {
                while (i < text.length && text[i] !== "\n") i++;
                continue;
            }
            if (ch === "/" && next === "*") {
                inBlockComment = true;
                i += 2;
                continue;
            }
            if (ch === '"') {
                inString = true;
                i++;
                continue;
            }
            if (ch === "{") {
                stack.push({ line });
                i++;
                continue;
            }
            if (ch === "}") {
                const open = stack.pop();
                if (open && open.line !== line) {
                    ranges.push(new vscode.FoldingRange(open.line, line));
                }
                i++;
                continue;
            }
            if (ch === "\n") {
                line++;
                i++;
                continue;
            }
            i++;
        }

        return ranges;
    }
}