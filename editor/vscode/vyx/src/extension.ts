import * as vscode from "vscode";
import { VyxClient } from "./client";
import { VyxDiagnostics } from "./diagnostic";
import {
    VyxCompletionProvider,
    VyxHoverProvider,
    VyxDocumentSymbolProvider,
    VyxDocumentFormatProvider,
    VyxEditingProvider,
    VyxFoldingRangeProvider,
    VyxDefinitionProvider,
} from "./providers/index";
import { VyxRenameProvider } from "./providers/rename";
import { VyxSignatureHelpProvider } from "./providers/signature";
import { VyxCodeActionProvider } from "./providers/codeActions";

export function activate(context: vscode.ExtensionContext): void {
    const bin = vscode.workspace.getConfiguration("vyx").get<string>("bin", "vyx");
    const client = new VyxClient(bin);
    const diagnostics = new VyxDiagnostics(client);

    /* ---------- Status bar language indicator ---------- */
    const statusBar = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Left, 100);
    statusBar.text = "$(gear) Vyx";
    statusBar.tooltip = "Vyx language server active";
    statusBar.show();
    context.subscriptions.push(statusBar);
    const updateStatusBar = () => {
        const file = vscode.window.activeTextEditor?.document;
        statusBar.text = file?.languageId === "vyx" ? "$(gear) Vyx" : "$(gear) Vyx";
    };
    vscode.window.onDidChangeActiveTextEditor(updateStatusBar);
    vscode.workspace.onDidSaveTextDocument(updateStatusBar);
    updateStatusBar();

    /* ---------- Language feature providers ---------- */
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
    const rename = vscode.languages.registerRenameProvider(
        { language: "vyx", scheme: "file" },
        new VyxRenameProvider()
    );
    const signature = vscode.languages.registerSignatureHelpProvider(
        { language: "vyx", scheme: "file" },
        new VyxSignatureHelpProvider(),
        "(", ","
    );
    const codeActions = vscode.languages.registerCodeActionsProvider(
        { language: "vyx", scheme: "file" },
        new VyxCodeActionProvider(client),
        { providedCodeActionKinds: VyxCodeActionProvider.providedCodeActionKinds }
    );

    /* ---------- Commands ---------- */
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

    const declareSymbol = vscode.commands.registerCommand(
        "vyx.declareSymbol",
        async (uri: vscode.Uri, pos: vscode.Position, sym: string) => {
            const doc = await vscode.workspace.openTextDocument(uri);
            const editor = await vscode.window.showTextDocument(doc);
            const line = doc.lineAt(pos.line);
            const indent = /^(\s*)/.exec(line.text)?.[1] ?? "";
            const insertion = `\n${indent}let ${sym} = nil;`;
            await editor.edit((editBuilder) => {
                editBuilder.insert(pos, insertion);
            });
        }
    );

    const buildFile = vscode.commands.registerCommand("vyx.buildFile", async () => {
        const editor = vscode.window.activeTextEditor;
        if (!editor || editor.document.languageId !== "vyx") {
            void vscode.window.showWarningMessage("Open a .vyx file first");
            return;
        }
        const result = await client.build(editor.document.uri.fsPath);
        if (result.ok) {
            void vscode.window.showInformationMessage(`Vyx: built ${result.output ?? ""}`);
        } else {
            void vscode.window.showErrorMessage(`Vyx: build failed\n${result.stderr}`);
        }
    });

    const disasmFile = vscode.commands.registerCommand("vyx.disasmFile", async () => {
        const editor = vscode.window.activeTextEditor;
        if (!editor || editor.document.languageId !== "vyx") {
            void vscode.window.showWarningMessage("Open a .vyx file first");
            return;
        }
        const result = await client.disasm(editor.document.uri.fsPath);
        const channel = vscode.window.createOutputChannel("Vyx Disasm");
        channel.appendLine(result.stdout || result.stderr);
        channel.show();
    });

    const statsFile = vscode.commands.registerCommand("vyx.statsFile", async () => {
        const editor = vscode.window.activeTextEditor;
        if (!editor || editor.document.languageId !== "vyx") {
            void vscode.window.showWarningMessage("Open a .vyx file first");
            return;
        }
        const result = await client.stats(editor.document.uri.fsPath);
        const channel = vscode.window.createOutputChannel("Vyx Stats");
        channel.appendLine(result.stdout || result.stderr);
        channel.show();
    });

    const emitLlvm = vscode.commands.registerCommand("vyx.emitLlvm", async () => {
        const editor = vscode.window.activeTextEditor;
        if (!editor || editor.document.languageId !== "vyx") {
            void vscode.window.showWarningMessage("Open a .vyx file first");
            return;
        }
        const result = await client.emitLlvm(editor.document.uri.fsPath);
        if (result.code === 0) {
            void vscode.window.showInformationMessage("Vyx: LLVM IR emitted");
        } else {
            void vscode.window.showErrorMessage(`Vyx: emit-llvm failed\n${result.stderr}`);
        }
    });

    const runRepl = vscode.commands.registerCommand("vyx.runRepl", async () => {
        const terminal = vscode.window.createTerminal("Vyx REPL");
        terminal.sendText("vyx repl");
        terminal.show();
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
        rename,
        signature,
        codeActions,
        runFile,
        checkFile,
        fmtFile,
        declareSymbol,
        buildFile,
        disasmFile,
        statsFile,
        emitLlvm,
        runRepl
    );

    diagnostics.checkEditor();
}

export function deactivate(): void {
    // nothing to clean up
}
