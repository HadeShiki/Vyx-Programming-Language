package com.vyx.jetbrains

import com.intellij.openapi.fileTypes.LanguageFileType

object VyxBundleFileType : LanguageFileType(com.intellij.lang.Language.ANY) {
    override fun getName(): String = "Vyx Bundle"
    override fun getDescription(): String = "Vyx compiled bundle"
    override fun getDefaultExtension(): String = "vxx"
    override fun getIcon(): javax.swing.Icon = com.intellij.openapi.util.IconLoader.getIcon("/icons/vxx.png", javaClass)
}
