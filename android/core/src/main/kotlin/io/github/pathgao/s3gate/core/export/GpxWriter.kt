package io.github.pathgao.s3gate.core.export

import io.github.pathgao.s3gate.core.record.TrackRow
import java.time.Instant
import java.time.temporal.ChronoUnit
import java.util.Locale
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import java.io.File
import java.io.OutputStream

/**
 * GPX 1.1（设计文档 2.5 导出）：只写有定位的行。心率、踏频写 Garmin TrackPointExtension v1（gpxtpx），
 * 功率写 `<power>`（Strava、GoldenCheetah 认），速度写 `<s3:speed>`（m/s）。坐标 WGS-84。
 */
object GpxWriter {
    fun write(name: String, startUtcMs: Long, startT: Long, rows: List<TrackRow>): String = buildString {
        fun time(tMs: Long) = Instant.ofEpochMilli(startUtcMs + (tMs - startT)).truncatedTo(ChronoUnit.SECONDS).toString()
        append("""<?xml version="1.0" encoding="UTF-8"?>""").append('\n')
        append("""<gpx version="1.1" creator="S3-Gate" xmlns="http://www.topografix.com/GPX/1/1" """)
        append("""xmlns:gpxtpx="http://www.garmin.com/xmlschemas/TrackPointExtension/v1" xmlns:s3="https://github.com/pathgao/s3-gate/gpx/1">""").append('\n')
        append("  <metadata><time>").append(time(startT)).append("</time></metadata>\n")
        append("  <trk><name>").append(esc(name)).append("</name><trkseg>\n")
        rows.filter { it.lat != null && it.lon != null }.forEach { r ->
            append("""    <trkpt lat="${"%.7f".format(Locale.ROOT, r.lat)}" lon="${"%.7f".format(Locale.ROOT, r.lon)}">""")
            r.alt?.let { append("<ele>").append("%.1f".format(Locale.ROOT, it)).append("</ele>") }
            append("<time>").append(time(r.tMs)).append("</time>")
            if (r.hr != null || r.cad != null || r.pwr != null || r.speed != null) {
                append("<extensions>")
                r.pwr?.let { append("<power>").append(it).append("</power>") }
                r.speed?.let { append("<s3:speed>").append("%.2f".format(Locale.ROOT, it / 3.6)).append("</s3:speed>") }
                if (r.hr != null || r.cad != null) {
                    append("<gpxtpx:TrackPointExtension>")
                    r.hr?.let { append("<gpxtpx:hr>").append(it).append("</gpxtpx:hr>") }
                    r.cad?.let { append("<gpxtpx:cad>").append(it).append("</gpxtpx:cad>") }
                    append("</gpxtpx:TrackPointExtension>")
                }
                append("</extensions>")
            }
            append("</trkpt>\n")
        }
        append("  </trkseg></trk>\n</gpx>\n")
    }

    private fun esc(s: String) = s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
}

/** CSV 导出：记录目录里的文件原样打 zip（设计文档 2.5） */
object CsvZip {
    fun write(dir: File, out: OutputStream) {
        ZipOutputStream(out).use { z ->
            dir.listFiles()?.filter { it.isFile }?.sortedBy { it.name }?.forEach { f ->
                z.putNextEntry(ZipEntry("${dir.name}/${f.name}").apply { time = f.lastModified() })
                f.inputStream().use { it.copyTo(z) }
                z.closeEntry()
            }
        }
    }
}
