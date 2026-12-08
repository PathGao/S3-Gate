package io.github.pathgao.s3gate.core.record

/**
 * track.csv 的一行（设计文档 2.5）：1 Hz 合并行，手机 GPS + 仪表 G,LR + 手机算的坡度、爬升。无值是 null（文件里是空）。
 * [tMs] 手机单调时钟；[speed] 仪表仲裁后的车速（没连仪表时是 GPS 车速），[src] 来源（0 无 1 手机 2 传感器 3 OBD）；
 * [distM] 这次记录的距离（仪表里程的增量优先，仪表没数据时接手机距离）。
 */
data class TrackRow(
    val tMs: Long,
    val lat: Double?, val lon: Double?, val alt: Double?, val gpsKmh: Double?, val hdg: Int?, val acc: Double?,
    val speed: Double?, val src: Int, val distM: Double,
    val cad: Int?, val hr: Int?, val pwr: Int?, val bal: Int?,
    val grade: Double?, val ascM: Int?, val climbState: Int?,
) {
    fun csv(): String = listOf(
        tMs, lat?.let { "%.7f".format(java.util.Locale.ROOT, it) }, lon?.let { "%.7f".format(java.util.Locale.ROOT, it) }, f1(alt), f1(gpsKmh), hdg, f1(acc),
        f1(speed), src, f1(distM), cad, hr, pwr, bal, f1(grade), ascM, climbState,
    ).joinToString(",") { it?.toString() ?: "" }

    companion object {
        const val HEADER = "t_ms,lat,lon,alt,gps_kmh,hdg,acc,speed,src,dist_m,cad,hr,pwr,bal,grade,asc_m,climb_state"

        private fun f1(v: Double?) = v?.let { "%.1f".format(java.util.Locale.ROOT, it) }

        fun parse(line: String): TrackRow? = runCatching {
            val f = line.split(',')
            require(f.size == 17)
            fun d(i: Int) = f[i].takeIf { it.isNotEmpty() }?.toDouble()
            fun n(i: Int) = f[i].takeIf { it.isNotEmpty() }?.toInt()
            TrackRow(f[0].toLong(), d(1), d(2), d(3), d(4), n(5), d(6), d(7), f[8].toInt(), f[9].toDouble(),
                n(10), n(11), n(12), n(13), d(14), n(15), n(16))
        }.getOrNull()
    }
}

/** g.csv 一行：10 Hz 倾角和 G 值（摩托、汽车） */
data class GRow(val tMs: Long, val leanDeg: Double?, val gLat: Double?, val gLon: Double?) {
    fun csv() = listOf(tMs, leanDeg?.let { "%.1f".format(java.util.Locale.ROOT, it) },
        gLat?.let { "%.2f".format(java.util.Locale.ROOT, it) }, gLon?.let { "%.2f".format(java.util.Locale.ROOT, it) }).joinToString(",") { it?.toString() ?: "" }

    companion object { const val HEADER = "t_ms,lean_deg,g_lat,g_lon" }
}

/**
 * model.csv 一行（设计文档 2.5）：1 Hz 仪表骑行模型 `G,LM`。[tMs] 是手机时钟（收到时刻，和 track.csv 同一个基准）。
 * 方向 0 无 1 换重 2 换轻；[pwrEst] 没有功率计时仪表的估算功率（5.5.3：单独一列，不进 FIT 的 power）。无值是空
 */
data class ModelRow(
    val tMs: Long, val wbalJ: Int?, val zone: Int?, val tgtLo: Int?, val tgtHi: Int?, val shiftDir: Int,
    val front: Int?, val rear: Int?, val tgtCad: Int?, val pwrEst: Int?,
) {
    fun csv() = listOf(tMs, wbalJ, zone, tgtLo, tgtHi, shiftDir, front, rear, tgtCad, pwrEst).joinToString(",") { it?.toString() ?: "" }

    companion object {
        const val HEADER = "t_ms,wbal_j,zone,tgt_lo,tgt_hi,shift_dir,front,rear,tgt_cad,pwr_est"

        fun parse(line: String): ModelRow? = runCatching {
            val f = line.split(',')
            require(f.size == 10)
            fun n(i: Int) = f[i].takeIf { it.isNotEmpty() }?.toInt()
            ModelRow(f[0].toLong(), n(1), n(2), n(3), n(4), f[5].toInt(), n(6), n(7), n(8), n(9))
        }.getOrNull()
    }
}

/** events.csv 一行 */
data class EventRow(val tMs: Long, val kind: String, val detail: String = "") {
    fun csv() = "$tMs,$kind,${detail.replace(',', ' ').replace('\n', ' ')}"

    companion object {
        const val HEADER = "t_ms,kind,detail"
        fun parse(line: String): EventRow? = line.split(',', limit = 3).takeIf { it.size >= 2 }?.let { f ->
            f[0].toLongOrNull()?.let { EventRow(it, f[1], f.getOrElse(2) { "" }) }
        }
    }
}
