package io.github.pathgao.s3gate.ride

import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.core.content.FileProvider
import io.github.pathgao.s3gate.BuildConfig
import io.github.pathgao.s3gate.core.export.CsvZip
import io.github.pathgao.s3gate.core.export.FitInfo
import io.github.pathgao.s3gate.core.export.FitWriter
import io.github.pathgao.s3gate.core.export.GpxWriter
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.record.Summary
import java.io.File

/** 导出格式（设计文档 2.5）：FIT 只给自行车、摩托 */
enum class ExportKind(val ext: String, val mime: String, val label: String) {
    FIT("fit", "application/vnd.ant.fit", "FIT"), GPX("gpx", "application/gpx+xml", "GPX"), CSV("zip", "application/zip", "CSV（zip）");
    fun allowed(m: Mode) = this != FIT || m != Mode.CAR
}

/** 导出：在 cache/exports 生成文件，分享走 FileProvider + ACTION_SEND，存到用户目录走 SAF（OpenRide ANDROID.md 10.2） */
object Exporter {
    fun fileName(s: Summary, k: ExportKind) = "s3gate-${s.id}-${s.mode.name.lowercase()}.${k.ext}"

    /** 生成导出文件，返回路径。在后台线程调 */
    fun build(ctx: Context, s: Summary, k: ExportKind): File {
        val store = RideHub.store()
        val dir = File(ctx.cacheDir, "exports").also { it.mkdirs() }
        val out = File(dir, fileName(s, k))
        when (k) {
            ExportKind.FIT -> {
                val meta = store.meta(s.id) ?: error("记录没有 meta.json")
                val startT = (meta["start_t"] as Double).toLong()
                val ftp = (meta["ftp"] as Double?)?.toInt() ?: 0
                val v = BuildConfig.VERSION_NAME.split('.').map { it.toIntOrNull() ?: 0 }
                val info = FitInfo(s.mode, s.startUtcMs, startT, s.tzS, swVersionX100 = v.getOrElse(0) { 0 } * 100 + v.getOrElse(1) { 0 } * 10 + v.getOrElse(2) { 0 }, ftpW = ftp)
                out.writeBytes(FitWriter.write(info, store.track(s.id), store.events(s.id)))
            }
            ExportKind.GPX -> {
                val meta = store.meta(s.id) ?: error("记录没有 meta.json")
                out.writeText(GpxWriter.write("S3-Gate ${s.mode.label} ${s.id}", s.startUtcMs, (meta["start_t"] as Double).toLong(), store.track(s.id)))
            }
            ExportKind.CSV -> out.outputStream().use { CsvZip.write(store.dir(s.id), it) }
        }
        return out
    }

    fun share(ctx: Context, f: File, k: ExportKind) {
        val uri = FileProvider.getUriForFile(ctx, "${ctx.packageName}.files", f)
        val send = Intent(Intent.ACTION_SEND).setType(k.mime).putExtra(Intent.EXTRA_STREAM, uri).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        ctx.startActivity(Intent.createChooser(send, "导出 ${k.label}").addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
    }

    /** SAF 存到用户选的位置 */
    fun saveTo(ctx: Context, f: File, uri: Uri) {
        ctx.contentResolver.openOutputStream(uri)?.use { o -> f.inputStream().use { it.copyTo(o) } } ?: error("打不开目标文件")
    }
}
