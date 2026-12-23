package com.vyx.jetbrains.actions

import com.intellij.openapi.actionSystem.AnAction
import com.intellij.openapi.actionSystem.AnActionEvent
import com.intellij.openapi.actionSystem.CommonDataKeys
import com.intellij.openapi.ui.Messages

abstract class VyxFileAction(private val subcommand: String) : AnAction() {
    override fun actionPerformed(e: AnActionEvent) {
        val file = e.getData(CommonDataKeys.VIRTUAL_FILE) ?: return
        val path = file.path
        val process = ProcessBuilder("vyx", subcommand, path).start()
        val output = process.inputStream.bufferedReader().readText()
        val errors = process.errorStream.bufferedReader().readText()
        process.waitFor()
        if (errors.isNotBlank()) Messages.showErrorDialog(errors, "Vyx $subcommand")
        else Messages.showInfoMessage(output.ifBlank { "Done" }, "Vyx $subcommand")
    }
}

class RunFileAction : VyxFileAction("run")
class BuildFileAction : VyxFileAction("build")
class DisasmFileAction : VyxFileAction("disasm")
