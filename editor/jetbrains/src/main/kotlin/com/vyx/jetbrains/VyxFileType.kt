package com.vyx.jetbrains

import com.intellij.openapi.fileTypes.LanguageFileType
import com.intellij.openapi.util.IconLoader
import javax.swing.Icon

object VyxFileType : LanguageFileType(VyxLanguage) {
    override fun getName(): String = "Vyx"
    override fun getDescription(): String = "Vyx language file"
    override fun getDefaultExtension(): String = "vyx"
    override fun getIcon(): Icon = IconLoader.getIcon("/icons/vyx.ico", javaClass)
}
