import org.jetbrains.kotlin.gradle.dsl.JvmTarget

// 纯 JVM：协议编解码、链路状态机。PC 上跑单测（docs/phone-app-design.md 4.1）
plugins {
    alias(libs.plugins.kotlin.jvm)
    `java-test-fixtures`
}

java { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
kotlin { compilerOptions { jvmTarget.set(JvmTarget.JVM_17) } }

dependencies {
    testImplementation(libs.junit)
    testImplementation(kotlin("test-junit"))
}

// 共享测试向量（docs/phone-app-design.md 第 7 节）：固件 test/test_s3ext.c 读同一个文件
tasks.withType<Test>().configureEach {
    val vectors = rootProject.file("../test/vectors/s3ext.txt")
    inputs.file(vectors)
    systemProperty("s3.vectors", vectors.absolutePath)
}
