import * as vscode from "vscode";
import * as path from "path";
import { VyxClient } from "./client";
import { VyxDiagnostics } from "./diagnostic";
import { vyxOutput } from "./output";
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
import { VyxSemanticTokensProvider } from "./semanticTokens";
import { VyxCodeLensProvider } from "./codeLens";
import { VyxTaskProvider } from "./taskProvider";

const VYXS = ["vyx", "vyx-pkg"] as const;
const isRunnable = (lang: string): boolean => lang === "vyx";

function requireEditor(): vscode.TextEditor | undefined {
    const editor = vscode.window.activeTextEditor;
    if (!editor || (editor.document.languageId !== "vyx" && editor.document.languageId !== "vyx-pkg")) {
        void vscode.window.showWarningMessage("Open a .vyx or vyx.pkg file first");
        return undefined;
    }
    return editor;
}

export function activate(context: vscode.ExtensionContext): void {
    const client = new VyxClient(
        vscode.workspace.getConfiguration("vyx").get<string>("bin", "vyx"),
        vscode.workspace.getConfiguration("vyx").get<string>("selfhostBin", "")
    );
    const diagnostics = new VyxDiagnostics(client);
    const semanticTokens = new VyxSemanticTokensProvider();
    const codeLens = new VyxCodeLensProvider();
    const taskProvider = new VyxTaskProvider();

    /* ---------- Status bar: resolved binary + language ---------- */
    const statusBar = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Left, 100);
    statusBar.command = "vyx.showBin";
    context.subscriptions.push(statusBar);
    const updateStatusBar = async () => {
        const doc = vscode.window.activeTextEditor?.document;
        if (!doc || (doc.languageId !== "vyx" && doc.languageId !== "vyx-pkg")) {
            statusBar.text = "$(gear) Vyx";
            statusBar.show();
            return;
        }
        try {
            const bin = await client.resolveBin();
            statusBar.text = doc.languageId === "vyx-pkg"
                ? `$(package) Vyx pkg (${path.basename(bin)})`
                : `$(gear) Vyx (${path.basename(bin)})`;
        } catch {
            statusBar.text = "$(gear) Vyx";
        }
        statusBar.show();
    };
    vscode.window.onDidChangeActiveTextEditor(updateStatusBar);
    vscode.workspace.onDidChangeConfiguration(updateStatusBar);
    updateStatusBar();

    /* ---------- Semantic tokens ---------- */
    const semanticTokensReg = vscode.languages.registerDocumentSemanticTokensProvider(
        { language: "vyx", scheme: "file" },
        semanticTokens,
        semanticTokens.getLegend()
    );
    const semanticTokensPkgReg = vscode.languages.registerDocumentSemanticTokensProvider(
        { language: "vyx-pkg", scheme: "file" },
        semanticTokens,
        semanticTokens.getLegend()
    );

    /* ---------- CodeLens (vyx sources only; manifests aren't runnable) ---------- */
    const codeLensReg = vscode.languages.registerCodeLensProvider(
        { language: "vyx", scheme: "file" },
        codeLens
    );

    /* ---------- Task provider ---------- */
    const taskReg = vscode.tasks.registerTaskProvider("vyx", taskProvider);

    /* ---------- Language feature providers (vyx + vyx-pkg) ---------- */
    const regBoth = <T>(register: (lang: string) => vscode.Disposable): vscode.Disposable[] =>
        VYXS.map(register);

    const completion = regBoth((lang) => vscode.languages.registerCompletionItemProvider(
        { language: lang, scheme: "file" }, new VyxCompletionProvider(), ".", "(", " "
    ));
    const hover = regBoth((lang) => vscode.languages.registerHoverProvider(
        { language: lang, scheme: "file" }, new VyxHoverProvider()
    ));
    const symbols = regBoth((lang) => vscode.languages.registerDocumentSymbolProvider(
        { language: lang, scheme: "file" }, new VyxDocumentSymbolProvider()
    ));
    const format = regBoth((lang) => vscode.languages.registerDocumentFormattingEditProvider(
        { language: lang, scheme: "file" }, new VyxDocumentFormatProvider(client)
    ));
    const editing = regBoth((lang) => vscode.languages.registerOnTypeFormattingEditProvider(
        { language: lang, scheme: "file" }, new VyxEditingProvider(), ";"
    ));
    const folding = regBoth((lang) => vscode.languages.registerFoldingRangeProvider(
        { language: lang, scheme: "file" }, new VyxFoldingRangeProvider()
    ));
    const definition = regBoth((lang) => vscode.languages.registerDefinitionProvider(
        { language: lang, scheme: "file" }, new VyxDefinitionProvider()
    ));
    const rename = regBoth((lang) => vscode.languages.registerRenameProvider(
        { language: lang, scheme: "file" }, new VyxRenameProvider()
    ));
    const signature = regBoth((lang) => vscode.languages.registerSignatureHelpProvider(
        { language: lang, scheme: "file" }, new VyxSignatureHelpProvider(), "(", ","
    ));
    const codeActions = regBoth((lang) => vscode.languages.registerCodeActionsProvider(
        { language: lang, scheme: "file" },
        new VyxCodeActionProvider(client),
        { providedCodeActionKinds: VyxCodeActionProvider.providedCodeActionKinds }
    ));

    /* ---------- Helpers ---------- */
    const logResult = (label: string, res: { ok: boolean; stdout?: string; output?: string | null; stderr: string }): boolean => {
        vyxOutput.appendLine(`=== ${label} ===`);
        const text = res.stdout ?? res.output ?? "";
        if (text) vyxOutput.append(text);
        if (res.stderr) vyxOutput.append(res.stderr);
        vyxOutput.appendLine("");
        return res.ok;
    };

    const showOutputIfErrors = (ok: boolean) => {
        if (!ok) {
            vyxOutput.show(true);
        } else if (vscode.workspace.getConfiguration("vyx").get<boolean>("showOutputOnRun", true)) {
            vyxOutput.show(false);
        }
    };

    /* ---------- Commands ---------- */
    const runFile = vscode.commands.registerCommand("vyx.runFile", async () => {
        const editor = requireEditor();
        if (!editor) return;
        if (!isRunnable(editor.document.languageId)) {
            void vscode.window.showWarningMessage("Vyx: manifests (vyx.pkg) are not runnable");
            return;
        }
        vyxOutput.show(true);
        vyxOutput.appendLine(`\n> vyx run ${editor.document.uri.fsPath}`);
        const bin = await client.resolveBin();
        const res = await client.runFile(editor.document.uri.fsPath);
        logResult("run", { ok: res.code === 0, stdout: res.stdout, stderr: res.stderr });
        showOutputIfErrors(res.code === 0);
    });

    const runFileTerminal = vscode.commands.registerCommand("vyx.runFileTerminal", async () => {
        const editor = requireEditor();
        if (!editor) return;
        const bin = await client.resolveBin();
        const terminal = vscode.window.createTerminal("Vyx Run (terminal)");
        terminal.sendText(`"${bin}" run "${editor.document.uri.fsPath}"`);
        terminal.show();
    });

    const buildFile = vscode.commands.registerCommand("vyx.buildFile", async () => {
        const editor = requireEditor();
        if (!editor) return;
        if (!isRunnable(editor.document.languageId)) {
            void vscode.window.showWarningMessage("Vyx: manifests (vyx.pkg) have no buildable entry point");
            return;
        }
        vyxOutput.show(true);
        vyxOutput.appendLine(`\n> vyx build ${editor.document.uri.fsPath}`);
        const res = await client.build(editor.document.uri.fsPath);
        logResult("build", res);
        if (!res.ok) vyxOutput.show(true);
    });

    const disasmFile = vscode.commands.registerCommand("vyx.disasmFile", async () => {
        const editor = requireEditor();
        if (!editor) return;
        if (!isRunnable(editor.document.languageId)) {
            void vscode.window.showWarningMessage("Vyx: manifests (vyx.pkg) are not disassemblable");
            return;
        }
        vyxOutput.show(true);
        vyxOutput.appendLine(`\n> vyx disasm ${editor.document.uri.fsPath}`);
        const res = await client.disasm(editor.document.uri.fsPath);
        logResult("disasm", { ok: res.code === 0, stdout: res.stdout, stderr: res.stderr });
    });

    const statsFile = vscode.commands.registerCommand("vyx.statsFile", async () => {
        const editor = requireEditor();
        if (!editor) return;
        if (!isRunnable(editor.document.languageId)) {
            void vscode.window.showWarningMessage("Vyx: manifests (vyx.pkg) have no statistics");
            return;
        }
        vyxOutput.show(true);
        vyxOutput.appendLine(`\n> vyx stats ${editor.document.uri.fsPath}`);
        const res = await client.stats(editor.document.uri.fsPath);
        logResult("stats", { ok: res.code === 0, stdout: res.stdout, stderr: res.stderr });
    });

    const emitLlvm = vscode.commands.registerCommand("vyx.emitLlvm", async () => {
        const editor = requireEditor();
        if (!editor) return;
        if (!isRunnable(editor.document.languageId)) {
            void vscode.window.showWarningMessage("Vyx: manifests (vyx.pkg) cannot emit LLVM IR");
            return;
        }
        vyxOutput.show(true);
        vyxOutput.appendLine(`\n> vyx --emit-llvm ${editor.document.uri.fsPath}`);
        const res = await client.emitLlvm(editor.document.uri.fsPath);
        logResult("emit-llvm", { ok: res.code === 0, stdout: res.stdout, stderr: res.stderr });
        if (res.code === 0) {
            void vscode.window.showInformationMessage("Vyx: LLVM IR emitted");
        } else {
            vyxOutput.show(true);
        }
    });

    const checkFile = vscode.commands.registerCommand("vyx.checkFile", async () => {
        const editor = requireEditor();
        if (!editor) return;
        const result = await client.check(editor.document.uri.fsPath);
        if (result.ok) {
            vyxOutput.appendLine(`✓ ${editor.document.fileName}: check passed`);
        } else {
            vyxOutput.appendLine(`✗ ${editor.document.fileName}: ${result.diagnostics.length} issue(s)`);
            vyxOutput.show(true);
        }
        diagnostics.checkEditor();
    });

    const fmtFile = vscode.commands.registerCommand("vyx.formatFile", async () => {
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

    const runRepl = vscode.commands.registerCommand("vyx.runRepl", async () => {
        const bin = await client.resolveBin();
        const terminal = vscode.window.createTerminal("Vyx REPL");
        terminal.sendText(`"${bin}" repl`);
        terminal.show();
    });

    const buildSelfhost = vscode.commands.registerCommand("vyx.buildSelfhost", async () => {
        vyxOutput.show(true);
        vyxOutput.appendLine("\n> vyx build src/main.cpp (selfhost)");
        const res = await client.buildSelfhost();
        logResult("build-selfhost", res);
        if (!res.ok) vyxOutput.show(true);
    });

    const detectBin = vscode.commands.registerCommand("vyx.detectBin", async () => {
        vyxOutput.show(true);
        vyxOutput.appendLine("\n=== Vyx binary detection ===");
        const candidates = [
            "vyx",
            "build/release/vyx.exe",
            "build/release/vyx",
            "build/debug/vyx.exe",
            "build/debug/vyx",
            "./vyx.exe",
            "./vyx"
        ];
        for (const c of candidates) {
            vyxOutput.appendLine(`  ${c}`);
        }
        try {
            const bin = await client.resolveBin();
            vyxOutput.appendLine(`\nResolved: ${bin}`);
        } catch {
            vyxOutput.appendLine("\nNo vyx binary found. Set vyx.bin in settings.");
        }
    });

    const showBin = vscode.commands.registerCommand("vyx.showBin", async () => {
        try {
            const bin = await client.resolveBin();
            vyxOutput.show(true);
            vyxOutput.appendLine(`Vyx binary: ${bin}`);
        } catch {
            void vscode.window.showErrorMessage("Vyx: no binary found; set vyx.bin");
        }
    });

    context.subscriptions.push(
        diagnostics,
        semanticTokensReg,
        semanticTokensPkgReg,
        codeLensReg,
        taskReg,
        ...completion,
        ...hover,
        ...symbols,
        ...format,
        ...editing,
        ...folding,
        ...definition,
        ...rename,
        ...signature,
        ...codeActions,
        runFile,
        runFileTerminal,
        buildFile,
        disasmFile,
        statsFile,
        emitLlvm,
        checkFile,
        fmtFile,
        declareSymbol,
        runRepl,
        buildSelfhost,
        detectBin,
        showBin
    );

    diagnostics.checkEditor();
    updateStatusBar();
}

export function deactivate(): void {
    // nothing to clean up
}