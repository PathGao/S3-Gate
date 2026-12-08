import org.jetbrains.kotlin.gradle.dsl.JvmTarget
import java.util.Properties

// Key 只放 android/local.properties（不进仓库，B5.md）：amap.key = 高德安卓 SDK Key，amap.webKey = 高德 Web 服务 Key，
// qweather.key / qweather.host = 和风天气。没填也能编译、能跑，相应功能在界面上写「需要 … Key」
val local = Properties().apply { rootProject.file("local.properties").takeIf { it.exists() }?.inputStream()?.use { load(it) } }
fun localStr(k: String) = local.getProperty(k, "").trim().replace("\\", "").replace("\"", "")

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.android)
    alias(libs.plugins.kotlin.compose)
}

android {
    namespace = "io.github.pathgao.s3gate"
    compileSdk = 35

    defaultConfig {
        applicationId = "io.github.pathgao.s3gate"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "0.1.0"
        // 和 OpenRide full 变体一样只有高德一种地图（B5：不做 foss）
        manifestPlaceholders["amapKey"] = localStr("amap.key")
        buildConfigField("boolean", "HAS_AMAP_KEY", "${localStr("amap.key").isNotEmpty()}")
        buildConfigField("String", "AMAP_WEB_KEY", "\"${localStr("amap.webKey")}\"")
        buildConfigField("String", "QWEATHER_KEY", "\"${localStr("qweather.key")}\"")
        buildConfigField("String", "QWEATHER_HOST", "\"${localStr("qweather.host").ifEmpty { "devapi.qweather.com" }}\"")
        // 高德的 .so 只有这两种（和 OpenRide 一样）；x86_64 模拟器靠系统的 ARM 转译跑
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a") }
    }

    // 公开版不带 devlink（作者个人的现场调试回传，docs/devlink.md）；个人版多编 src/personal、src/testPersonal
    flavorDimensions += "edition"
    productFlavors {
        create("public") { dimension = "edition" }
        create("personal") { dimension = "edition" }
    }

    buildFeatures { compose = true; buildConfig = true }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    testOptions { unitTests.isReturnDefaultValues = true }
    // HiveMQ 客户端带的 Netty 各 jar 里有同名的元数据文件，打包时会冲突；App 用不到它们
    packaging { resources { excludes += listOf("META-INF/INDEX.LIST", "META-INF/io.netty.versions.properties") } }
}

kotlin { compilerOptions { jvmTarget.set(JvmTarget.JVM_17) } }

dependencies {
    implementation(project(":core"))
    implementation(libs.core.ktx)
    implementation(libs.activity.compose)
    implementation(libs.lifecycle.runtime.compose)
    implementation(platform(libs.compose.bom))
    implementation(libs.compose.ui)
    implementation(libs.compose.material3)
    implementation(libs.coroutines.android)
    implementation(libs.amap.navi)
    "personalImplementation"(libs.hivemq.mqtt)   // devlink 中转的 MQTT 客户端，只进个人版
    // 假仪表（core 的 FakeGate）只进 debug 包（docs/phone-app-design.md 第 7 节）
    debugImplementation(testFixtures(project(":core")))

    testImplementation(libs.junit)
    testImplementation(kotlin("test-junit"))
    testImplementation(libs.coroutines.test)
}
