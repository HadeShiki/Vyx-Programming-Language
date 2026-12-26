import * as vscode from "vscode";

/*
 * Task provider that contributes dynamic Vyx build/run tasks to the VS Code
 * Tasks view, wired to the shared $vyx problem matcher so diagnostics jump
 * to the exact line/column in the Problems panel.
 */
export class VyxTaskProvider implements vscode.TaskProvider {
    provideTasks(token: vscode.CancellationToken): Promise<vscode.Task[]> {
        const tasks: vscode.Task[] = [];
        const scope = vscode.workspace.workspaceFolders?.[0];
        if (!scope) return Promise.resolve(tasks);

        const file = scope.uri.fsPath;

        tasks.push(
            this.makeTask("Vyx: Build project", "build", ["build", file], scope),
            this.makeTask("Vyx: Run project", "run", ["run", file], scope)
        );
        return Promise.resolve(tasks);
    }

    resolveTask(_task: vscode.Task, _token: vscode.CancellationToken): vscode.Task | undefined {
        return _task;
    }

    private makeTask(
        label: string,
        type: "build" | "run",
        args: string[],
        scope: vscode.WorkspaceFolder
    ): vscode.Task {
        const exec = new vscode.ShellExecution(vscode.workspace.getConfiguration("vyx").get<string>("bin", "vyx"), args, {
            cwd: scope.uri.fsPath
        });
        const task = new vscode.Task(
            { type },
            scope,
            label,
            "vyx",
            exec,
            ["$vyx"]
        );
        task.group = type === "build" ? vscode.TaskGroup.Build : vscode.TaskGroup.Test;
        return task;
    }
}