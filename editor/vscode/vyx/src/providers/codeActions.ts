import * as vscode from "vscode";
import { VyxClient } from "../client";

/*
 * Code Actions / Quick Fix: suggests fixes from `vyx check` diagnostics.
 * Covers common error patterns such as missing `;`, invalid symbol names.
 */
export class VyxCodeActionProvider implements vscode.CodeActionProvider {
    public static readonly providedCodeActionKinds = [
        vscode.CodeActionKind.QuickFix,
    ];

    constructor(private readonly client: VyxClient) {}

    provideCodeActions(
        document: vscode.TextDocument,
        range: vscode.Range | vscode.Selection,
        context: vscode.CodeActionContext,
        _token: vscode.CancellationToken
    ): vscode.ProviderResult<(vscode.CodeAction | vscode.Command)[]> {
        const actions: vscode.CodeAction[] = [];

        for (const diag of context.diagnostics) {
            const msg = diag.message;

            /* missing semicolon at end of statement */
            const missingSemi = msg.match(/expected ';' after[^\n]*/);
            if (missingSemi) {
                const action = new vscode.CodeAction(
                    "Add `;` at end of statement",
                    vscode.CodeActionKind.QuickFix
                );
                action.diagnostics = [diag];
                const startLine = diag.range.start.line;
                const endLine = document.lineAt(startLine);
                const insertAt = new vscode.Position(startLine, endLine.text.length);
                action.edit = new vscode.WorkspaceEdit();
                action.edit.insert(document.uri, insertAt, ";");
                actions.push(action);
            }

            /* invalid / undefined function or variable */
            const undefinedSym = msg.match(/(?:'([A-Za-z_][A-Za-z0-9_]*)' is not (?:a function|defined)|undefined[^\n]*['"]([A-Za-z_][A-Za-z0-9_]*)['"])/);
            if (undefinedSym) {
                const sym = undefinedSym[1] ?? undefinedSym[2];
                if (sym) {
                    const action = new vscode.CodeAction(
                        `Declare '${sym}' before use`,
                        vscode.CodeActionKind.QuickFix
                    );
                    action.diagnostics = [diag];
                    action.command = {
                        command: "vyx.declareSymbol",
                        title: `Declare '${sym}'`,
                        arguments: [document.uri, diag.range.start, sym],
                    };
                    actions.push(action);
                }
            }

            /* type mismatch */
            if (msg.includes("type mismatch") || msg.includes("expected")) {
                const action = new vscode.CodeAction(
                    "Check argument types",
                    vscode.CodeActionKind.QuickFix
                );
                action.diagnostics = [diag];
                actions.push(action);
            }
        }

        return actions;
    }
}