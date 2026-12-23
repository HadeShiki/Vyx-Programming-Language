import * as vscode from "vscode";

/*
 * On-type formatting edit provider: เรียกเมื่อพิมพ์ `;`
 * จัดการเว้นบรรทัดและ indentation คร่าวๆ หลังจากเครื่องหมายคำสั่ง
 */
export class VyxEditingProvider implements vscode.OnTypeFormattingEditProvider {
    provideOnTypeFormattingEdits(
        document: vscode.TextDocument,
        position: vscode.Position,
        ch: string,
        _options: vscode.FormattingOptions,
        _token: vscode.CancellationToken
    ): vscode.ProviderResult<vscode.TextEdit[]> {
        if (ch !== ";") return [];
        const line = document.lineAt(position.line);
        const text = line.text;
        const trimmed = text.trimEnd();

        const edits: vscode.TextEdit[] = [];

        // ถ้าบรรทัดนี้ขึ้นต้นด้วย } (ปิดบล็อก) ให้ลด indentation ก่อนพิมพ์ ;
        if (/^\s*\}/.test(trimmed)) {
            const indent = /^(\s*)/.exec(trimmed)?.[1] ?? "";
            const newIndent = indent.length >= 2 ? indent.slice(0, -2) : "";
            edits.push(new vscode.TextEdit(line.range, newIndent + trimmed));
        }

        return edits;
    }
}