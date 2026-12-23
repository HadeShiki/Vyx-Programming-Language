import * as vscode from "vscode";

const IDENT_RE = /^[A-Za-z_][A-Za-z0-9_]*$/;

/*
 * Rename Symbol (F2): หาคำภายใต้ cursor แล้วเสนอ WorkspaceEdit ที่แทนที่
 * การอ้างอิงทั้งหมดในไฟล์ .vyx ทั่ว workspace (ยกเว้น node_modules).
 * ทำงานฝั่ง client ไม่ต้องพึ่ง LSP server / symbol table.
 */
export class VyxRenameProvider implements vscode.RenameProvider {
    async provideRenameEdits(
        document: vscode.TextDocument,
        position: vscode.Position,
        newName: string,
        _token: vscode.CancellationToken
    ): Promise<vscode.WorkspaceEdit | undefined> {
        if (!IDENT_RE.test(newName)) return undefined;

        const wordRange = document.getWordRangeAtPosition(position);
        if (!wordRange) return undefined;
        const oldName = document.getText(wordRange);
        if (!oldName || oldName === newName) return undefined;

        const edit = new vscode.WorkspaceEdit();
        const escaped = oldName.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
        const re = new RegExp(`\\b${escaped}\\b`, "g");

        const vyxFiles = await vscode.workspace.findFiles(
            "**/*.vyx",
            "**/node_modules/**",
        );

        for (const uri of vyxFiles) {
            const doc = await vscode.workspace.openTextDocument(uri);
            const text = doc.getText();
            let m: RegExpExecArray | null;
            while ((m = re.exec(text)) !== null) {
                const start = doc.positionAt(m.index);
                const end = doc.positionAt(m.index + oldName.length);
                edit.replace(doc.uri, new vscode.Range(start, end), newName);
            }
        }

        if (edit.size === 0) return undefined;
        return edit;
    }
}