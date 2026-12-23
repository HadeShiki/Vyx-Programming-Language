import * as vscode from "vscode";
import { VyxClient } from "../client";

/*
 * Code Actions / Quick Fix: เสนอการแก้ไขด่วนจาก diagnostics ของ `vyx check`
 * รองรับรูปแบบข้อผิดพลาดทั่วไป เช่น ขาด `;` ตัวแปร/ฟังก์ชันไม่ถูกต้อง เป็นต้น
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

            /* ขาดเครื่องหมาย `;` ท้ายคำสั่ง */
            const missingSemi = msg.match(/expected ';' after[^\n]*/);
            if (missingSemi) {
                const action = new vscode.CodeAction(
                    "เติม `;` ท้ายคำสั่ง",
                    vscode.CodeActionKind.QuickFix
                );
                action.diagnostics = [diag];
                const startLine = diag.range.start.line;
                const endLine = document.lineAt(startLine);
                const lastNonSpace = endLine.text.search(/\S|$/);
                const insertAt = new vscode.Position(startLine, endLine.text.length);
                action.edit = new vscode.WorkspaceEdit();
                action.edit.insert(document.uri, insertAt, ";");
                actions.push(action);
            }

            /* ฟังก์ชัน/ตัวแปรไม่ถูกต้อง / ไม่พบนิยาม */
            const undefinedSym = msg.match(/(?:'([A-Za-z_][A-Za-z0-9_]*)' is not (?:a function|defined)|undefined[^\n]*['"]([A-Za-z_][A-Za-z0-9_]*)['"])/);
            if (undefinedSym) {
                const sym = undefinedSym[1] ?? undefinedSym[2];
                if (sym) {
                    const action = new vscode.CodeAction(
                        `ประกาศ '${sym}' ก่อนใช้งาน`,
                        vscode.CodeActionKind.QuickFix
                    );
                    action.diagnostics = [diag];
                    action.command = {
                        command: "vyx.declareSymbol",
                        title: `ประกาศ '${sym}'`,
                        arguments: [document.uri, diag.range.start, sym],
                    };
                    actions.push(action);
                }
            }

            /* ชนิดข้อมูลไม่ตรงกัน */
            if (msg.includes("type mismatch") || msg.includes("expected")) {
                const action = new vscode.CodeAction(
                    "ตรวจสอบชนิดข้อมูลของอาร์กิวเมนต์",
                    vscode.CodeActionKind.QuickFix
                );
                action.diagnostics = [diag];
                actions.push(action);
            }
        }

        return actions;
    }
}