import * as vscode from "vscode";

/*
 * Go to Definition (F12): กระโดดไปที่ `fn`, `struct`, `enum`, `let`, `const`
 * ที่ตรงกับคำภายใต้ cursor โดยเลือกประกาศที่อยู่ใกล้บรรทัด cursor ที่สุด
 * ไม่ต้องพึ่ง LSP server / symbol table.
 */
export class VyxDefinitionProvider implements vscode.DefinitionProvider {
    provideDefinition(
        document: vscode.TextDocument,
        position: vscode.Position,
        _token: vscode.CancellationToken
    ): vscode.ProviderResult<vscode.Location> {
        const wordRange = document.getWordRangeAtPosition(position);
        if (!wordRange) return undefined;
        const word = document.getText(wordRange);
        if (!word || !/^[A-Za-z_][A-Za-z0-9_]*$/.test(word)) return undefined;

        const text = document.getText();
        const declarations: { line: number; col: number }[] = [];

        /* fn name( */
        const fnRe = new RegExp(`\\bfn\\s+${word.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")}\\s*\\(`, "g");
        let m: RegExpExecArray | null;
        while ((m = fnRe.exec(text)) !== null) {
            declarations.push(this.posAt(text, m.index));
        }

        /* struct Name { */
        const structRe = new RegExp(`\\bstruct\\s+${word.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")}\\s*\\{`, "g");
        while ((m = structRe.exec(text)) !== null) {
            declarations.push(this.posAt(text, m.index));
        }

        /* enum Name { */
        const enumRe = new RegExp(`\\benum\\s+${word.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")}\\s*\\{`, "g");
        while ((m = enumRe.exec(text)) !== null) {
            declarations.push(this.posAt(text, m.index));
        }

        /* let name = / const name = */
        const varRe = new RegExp(`\\b(let|const)\\s+${word.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")}\\s*=`, "g");
        while ((m = varRe.exec(text)) !== null) {
            declarations.push(this.posAt(text, m.index));
        }

        if (declarations.length === 0) return undefined;

        const cursorLine = position.line;
        let best: { line: number; col: number } | null = null;
        let bestDist = Infinity;
        for (const d of declarations) {
            const dist = Math.abs(d.line - cursorLine);
            if (dist < bestDist) {
                bestDist = dist;
                best = d;
            }
        }
        if (!best) return undefined;

        const start = new vscode.Position(best.line, best.col);
        return new vscode.Location(document.uri, start);
    }

    private posAt(text: string, index: number): { line: number; col: number } {
        let line = 0;
        let col = 0;
        for (let i = 0; i < index; i++) {
            if (text[i] === "\n") {
                line++;
                col = 0;
            } else {
                col++;
            }
        }
        return { line, col };
    }
}