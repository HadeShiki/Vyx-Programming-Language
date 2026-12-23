import * as vscode from "vscode";
import { VyxClient } from "./client";
import { VyxDiagnostics } from "./diagnostic";
import { VyxCompletionProvider } from "./completion";
import { VyxHoverProvider } from "./hover";
import { VyxDocumentSymbolProvider } from "./symbols";
import { VyxDocumentFormatProvider } from "./format";
import { VyxEditingProvider } from "./editing";
import { VyxFoldingRangeProvider } from "./folding";
import { VyxDefinitionProvider } from "./definition";

export function activate(context: vscode.ExtensionContext): void {
    const bin = vscode.workspace.getConfiguration("vyx").get<string>("bin", "vyx");
    const client = new VyxClient(bin);
    const diagnostics = new VyxDiagnostics(client);

    const completion = vscode.languages.registerCompletionItemProvider(
        { language: "vyx", scheme: "file" },
        new VyxCompletionProvider(),
        ".", "(", " "
    );
    const hover = vscode.languages.registerHoverProvider(
        { language: "vyx", scheme: "file" },
        new VyxHoverProvider()
    );
    const symbols = vscode.languages.registerDocumentSymbolProvider(
        { language: "vyx", scheme: "file" },
        new VyxDocumentSymbolProvider()
    );
    const format = vscode.languages.registerDocumentFormattingEditProvider(
        { language: "vyx", scheme: "file" },
        new VyxDocumentFormatProvider(client)
    );
    const editing = vscode.languages.registerOnTypeFormattingEditProvider(
        { language: "vyx", scheme: "file" },
        new VyxEditingProvider(),
        ";"
    );
    const folding = vscode.languages.registerFoldingRangeProvider(
        { language: "vyx", scheme: "file" },
        new VyxFoldingRangeProvider()
    );
    const definition = vscode.languages.registerDefinitionProvider(
        { language: "vyx", scheme: "file" },
        new VyxDefinitionProvider()
    );

    const runFile = vscode.commands.registerCommand("vyx.runFile", async () => {
        const editor = vscode.window.activeTextEditor;
        if (!editor || editor.document.languageId !== "vyx") {
            void vscode.window.showWarningMessage("Open a .vyx file first");
            return;
        }
        const terminal = vscode.window.createTerminal("Vyx Run");
        terminal.sendText(`vyx run "${editor.document.uri.fsPath}"`);
        terminal.show();
    });

    const checkFile = vscode.commands.registerCommand("vyx.checkFile", async () => {
        const editor = vscode.window.activeTextEditor;
        if (!editor || editor.document.languageId !== "vyx") {
            void vscode.window.showWarningMessage("Open a .vyx file first");
            return;
        }
        const result = await client.check(editor.document.uri.fsPath);
        if (result.ok) {
            void vscode.window.showInformationMessage("Vyx: check passed");
        } else {
            void vscode.window.showErrorMessage(`Vyx: ${result.diagnostics.length} issue(s)`);
        }
        diagnostics.checkEditor();
    });

    const fmtFile = vscode.commands.registerCommand("vyx.formatFile", async () => {
        const editor = vscode.window.activeTextEditor;
        if (!editor || editor.document.languageId !== "vyx") {
            void vscode.window.showWarningMessage("Open a .vyx file first");
            return;
        }
        await vscode.commands.executeCommand("editor.action.documentFormat");
    });

    context.subscriptions.push(
        diagnostics,
        completion,
        hover,
        symbols,
        format,
        editing,
        folding,
        definition,
        runFile,
        checkFile,
        fmtFile
    );

    diagnostics.checkEditor();
}

export function deactivate(): void {
    // nothing to clean up
}
