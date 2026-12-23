package com.vyx.jetbrains

import com.intellij.lang.Language
import com.intellij.openapi.project.Project
import com.intellij.platform.lsp.api.LspServerSupportProvider
import com.intellij.platform.lsp.api.LspServerDescriptor

class VyxLspServerSupportProvider : LspServerSupportProvider {
    override fun fileOpened(project: Project, file: com.intellij.openapi.vfs.VirtualFile, serverStarter: LspServerSupportProvider.LspServerStarter) {
        if (file.extension == "vyx") {
            serverStarter.ensureServerStarted(VyxLspServerDescriptor(project))
        }
    }
}

class VyxLspServerDescriptor(project: Project) : LspServerDescriptor(project, "Vyx LSP") {
    override fun isSupportedFile(file: com.intellij.openapi.vfs.VirtualFile): Boolean = file.extension == "vyx"
    override fun createCommandLine(): com.intellij.execution.configurations.GeneralCommandLine {
        return com.intellij.execution.configurations.GeneralCommandLine("vyx", "lsp")
    }
}
