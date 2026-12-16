import * as vscode from "vscode";

export function activate(context: vscode.ExtensionContext): void {
    console.log('Vyx extension activated');

    const runFile = vscode.commands.registerCommand("vyx.runFile", async () => {
        const editor = vscode.window.activeTextEditor;
        if (!editor || editor.document.languageId !== "vyx") {
            vscode.window.showWarningMessage("Open a .vyx file first");
            return;
        }
        const filePath = editor.document.uri.fsPath;
        const terminal = vscode.window.createTerminal("Vyx Run");
        terminal.sendText(`vyx run "${filePath}"`);
        terminal.show();
    });

    context.subscriptions.push(runFile);
}

export function deactivate(): void {
    // nothing to clean up
}
