plugins {
    alias(libs.plugins.android.application) apply false
    alias(libs.plugins.kotlin.android) apply false
    alias(libs.plugins.kotlin.jvm) apply false
    alias(libs.plugins.kotlin.compose) apply false
}

// 静态检查，照 OpenRide 的 checkConventions，只留「Key 不进仓库」一条（docs/phone-app-design.md 4.4）
tasks.register("checkConventions") {
    group = "verification"
    val sources = fileTree(rootDir) {
        include("**/*.kt", "**/*.kts", "**/*.xml", "**/*.properties", "**/*.toml")
        exclude("**/build/**", "**/.gradle/**", "local.properties")
    }
    inputs.files(sources)
    doLast {
        // 高德 Key 是 32 位十六进制；Key 只能来自 local.properties
        val keyLike = Regex("""(?i)(key|token|secret)\W{0,4}[0-9a-f]{32}\b""")
        val problems = sources.files.flatMap { f ->
            f.readLines().withIndex().mapNotNull { (i, line) ->
                if (keyLike.containsMatchIn(line)) "${f.relativeTo(rootDir)}:${i + 1} 像是写进了 Key 或令牌" else null
            }
        }
        if (problems.isNotEmpty()) throw GradleException(problems.joinToString("\n"))
    }
}
