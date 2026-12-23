plugins {
    id("java")
    id("org.jetbrains.intellij") version "1.17.4"
}

group = "com.vyx"
version = "0.3.0"

repositories {
    mavenCentral()
}

intellij {
    version.set("2024.1")
    type.set("IC")
    plugins.set(listOf("com.intellij.modules.lang"))
}

tasks {
    patchPluginXml {
        sinceBuild.set("241")
        untilBuild.set("251.*")
    }
}
