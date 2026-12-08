package io.github.pathgao.s3gate.core.record

import io.github.pathgao.s3gate.core.feed.FeedSnap
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import io.github.pathgao.s3gate.core.gate.proto.Mode
import java.io.BufferedWriter
import java.io.File

/**
 * 把这一秒的手机量和仪表 G,LR 合成 track.csv 的一行（设计文档 2.5）。
 * 仪表数据 3 秒内的算新鲜：车速、来源、踏频、心率、功率、平衡取仪表的；距离用仪表里程的增量（0..200 m 一步才认，
 * 仪表重启、清零时跳变的那一步改用手机距离）。仪表不新鲜时车速用 GPS，来源记 1（手机），距离接手机的增量。
 */
class TrackMerger {
    private var dist = 0.0
    private var lastGaugeDist: Int? = null
    private var lastPhoneDist: Double? = null

    fun row(tMs: Long, snap: FeedSnap, live: GateIn.Live?, liveAt: Long, climbState: Int? = null): TrackRow {
        val fresh = live != null && tMs - liveAt <= FRESH_MS
        val f = snap.fix?.takeIf { tMs - it.tMs <= FRESH_MS }
        val phoneStep = lastPhoneDist?.let { (snap.distM - it).takeIf { d -> d >= 0 } } ?: 0.0
        lastPhoneDist = snap.distM
        val gaugeStep = if (fresh) lastGaugeDist?.let { (live!!.distM - it).takeIf { d -> d in 0..200 } } else null
        lastGaugeDist = if (fresh) live!!.distM else null
        dist += gaugeStep?.toDouble() ?: phoneStep
        val gpsKmh = f?.kmh
        val speed = if (fresh) live!!.kmhX10?.let { it / 10.0 } else gpsKmh
        val src = if (fresh) live!!.src else if (gpsKmh != null) 1 else 0
        return TrackRow(
            tMs, f?.lat, f?.lon, snap.altM, gpsKmh, f?.bearing?.toInt(), f?.accM,
            speed, src, dist,
            if (fresh) live!!.cadence else null, if (fresh) live!!.hr else null, if (fresh) live!!.power else null, if (fresh) live!!.balance else null,
            snap.gradePct, snap.ascM, climbState,
        )
    }

    companion object { const val FRESH_MS = 3_000L }
}

/** 一次记录的摘要（meta.json 里、列表用）。无值是 null */
data class Summary(
    val id: String, val mode: Mode, val startUtcMs: Long, val tzS: Int,
    val elapsedS: Int, val timerS: Int, val movingS: Int, val distM: Double,
    val avgKmh: Double?, val maxKmh: Double?, val ascM: Int?,
    val avgHr: Int?, val maxHr: Int?, val avgPwr: Int?, val maxPwr: Int?, val avgCad: Int?,
    val gpsPoints: Int, val recovered: Boolean,
) {
    fun toMap(): Map<String, Any?> = linkedMapOf(
        "elapsed_s" to elapsedS, "timer_s" to timerS, "moving_s" to movingS, "dist_m" to distM, "avg_kmh" to avgKmh, "max_kmh" to maxKmh,
        "asc_m" to ascM, "avg_hr" to avgHr, "max_hr" to maxHr, "avg_pwr" to avgPwr, "max_pwr" to maxPwr, "avg_cad" to avgCad,
        "gps_points" to gpsPoints, "recovered" to recovered,
    )

    companion object {
        /** 从 track.csv 的行算（正常结束和被杀后补写走同一条路） */
        fun of(id: String, mode: Mode, startUtcMs: Long, startT: Long, tzS: Int, rows: List<TrackRow>, endT: Long?, recovered: Boolean): Summary {
            val moving = rows.filter { (it.speed ?: 0.0) >= 1.0 }
            fun avg(f: (TrackRow) -> Int?) = rows.mapNotNull(f).takeIf { it.isNotEmpty() }?.average()?.let { Math.round(it).toInt() }
            fun max(f: (TrackRow) -> Int?) = rows.mapNotNull(f).maxOrNull()
            val dist = rows.lastOrNull()?.distM ?: 0.0
            val end = endT ?: rows.lastOrNull()?.tMs ?: startT
            return Summary(
                id, mode, startUtcMs, tzS,
                ((end - startT) / 1000).toInt().coerceAtLeast(0), rows.size, moving.size, dist,
                if (moving.isNotEmpty()) dist / moving.size * 3.6 else null,
                rows.mapNotNull { it.speed }.maxOrNull(),
                rows.mapNotNull { it.ascM }.maxOrNull(),
                avg { it.hr }, max { it.hr }, avg { it.pwr }, max { it.pwr }, avg { r -> r.cad?.takeIf { it > 0 } },
                rows.count { it.lat != null }, recovered,
            )
        }

        fun fromMeta(m: Map<String, Any?>): Summary? = runCatching {
            fun i(k: String) = (m[k] as Double?)?.toInt()
            fun d(k: String) = m[k] as Double?
            Summary(
                m["id"] as String, Mode.of(i("mode")!!)!!, d("start_utc")!!.toLong(), i("tz_s") ?: 0,
                i("elapsed_s")!!, i("timer_s")!!, i("moving_s")!!, d("dist_m")!!, d("avg_kmh"), d("max_kmh"), i("asc_m"),
                i("avg_hr"), i("max_hr"), i("avg_pwr"), i("max_pwr"), i("avg_cad"), i("gps_points") ?: 0, m["recovered"] == true,
            )
        }.getOrNull()
    }
}

/**
 * 一次记录的目录（设计文档 2.5）：meta.json、track.csv、g.csv、events.csv，自行车有骑行模型时加 model.csv（第一条才建）。只追加；[flushIfDue] 每 5 秒 flush 一次。
 * 由 [RecordStore.start] 建。线程：只在一个线程里调。
 */
class RideRecorder internal constructor(val dir: File, val meta: Map<String, Any?>) {
    val id = meta["id"] as String
    private val track = open("track.csv", TrackRow.HEADER)
    private val g = open("g.csv", GRow.HEADER)
    private val events = open("events.csv", EventRow.HEADER)
    private var model: BufferedWriter? = null
    private var flushedAt: Long? = null
    var rows = 0; private set
    var lastRow: TrackRow? = null; private set

    private fun open(name: String, header: String): BufferedWriter {
        val f = File(dir, name)
        val fresh = !f.exists() || f.length() == 0L
        return BufferedWriter(java.io.FileWriter(f, Charsets.UTF_8, true), 16 * 1024).also {
            if (fresh) { it.write(header); it.newLine() }
        }
    }

    fun track(r: TrackRow) { track.write(r.csv()); track.newLine(); rows++; lastRow = r }
    fun g(r: GRow) { g.write(r.csv()); g.newLine() }
    fun event(e: EventRow) { events.write(e.csv()); events.newLine() }
    fun model(r: ModelRow) {
        val w = model ?: open("model.csv", ModelRow.HEADER).also { model = it }
        w.write(r.csv()); w.newLine()
    }

    fun flushIfDue(tMs: Long) {
        val at = flushedAt
        if (at == null) flushedAt = tMs else if (tMs - at >= FLUSH_MS) { flush(); flushedAt = tMs }
    }
    fun flush() { track.flush(); g.flush(); events.flush(); model?.flush() }
    internal fun close() {
        runCatching { flush() }; runCatching { track.close() }; runCatching { g.close() }; runCatching { events.close() }; runCatching { model?.close() }
    }

    companion object { const val FLUSH_MS = 5_000L }
}

/**
 * 记录目录的根（App 私有目录下的 records/）。一次记录一个子目录，名字就是 id（开始时刻 yyyyMMdd-HHmmss）。
 * 列表读各记录的 meta.json（[list] 读一次后缓存在内存，结束、删除时更新），代替设计里的 Room 表（B3.md）。
 */
class RecordStore(val root: File) {
    private var cache: MutableList<Summary>? = null

    /**
     * 开始一次记录：写 meta.json（还没有摘要），建空的 CSV。
     * [extra] 写进 meta 的其他项（仪表固件版本、骑手参数快照）
     */
    fun start(id: String, mode: Mode, startUtcMs: Long, startT: Long, tzS: Int, extra: Map<String, Any?> = emptyMap()): RideRecorder {
        val dir = File(root, id).also { it.mkdirs() }
        val meta = linkedMapOf<String, Any?>("id" to id, "mode" to mode.code, "start_utc" to startUtcMs, "start_t" to startT, "tz_s" to tzS, "done" to false)
        meta.putAll(extra)
        File(dir, META).writeText(MiniJson.write(meta))
        return RideRecorder(dir, meta)
    }

    /** 结束：关文件，从 track.csv 算摘要写回 meta.json */
    fun finish(r: RideRecorder, endT: Long): Summary {
        r.close()
        return finalize(r.dir, endT, recovered = false)!!
    }

    /** 被杀后重启：没结束的记录补写摘要（照 OpenRide PhoneRide 的 Restored，但这里直接收尾，不续记）。返回补好的 */
    fun recover(): List<Summary> = dirs().mapNotNull { d ->
        val m = readMeta(d) ?: return@mapNotNull null
        if (m["done"] == true) null else finalize(d, null, recovered = true)
    }

    fun list(): List<Summary> {
        val c = cache ?: dirs().mapNotNull { d -> readMeta(d)?.takeIf { it["done"] == true }?.let(Summary::fromMeta) }.toMutableList().also { cache = it }
        return c.sortedByDescending { it.startUtcMs }
    }

    fun dir(id: String) = File(root, id)
    fun meta(id: String) = readMeta(dir(id))
    fun track(id: String): List<TrackRow> = readTrack(dir(id))
    fun model(id: String): List<ModelRow> = File(dir(id), "model.csv").takeIf { it.exists() }?.readLines()?.drop(1)?.mapNotNull(ModelRow::parse) ?: emptyList()
    fun events(id: String): List<EventRow> = File(dir(id), "events.csv").takeIf { it.exists() }?.readLines()?.drop(1)?.mapNotNull(EventRow::parse) ?: emptyList()

    fun delete(id: String) { dir(id).deleteRecursively(); cache?.removeAll { it.id == id } }

    private fun finalize(dir: File, endT: Long?, recovered: Boolean): Summary? {
        val m = readMeta(dir) ?: return null
        val mode = Mode.of((m["mode"] as Double).toInt()) ?: return null
        val rows = readTrack(dir)
        val s = Summary.of(m["id"] as String, mode, (m["start_utc"] as Double).toLong(), (m["start_t"] as Double).toLong(),
            (m["tz_s"] as Double?)?.toInt() ?: 0, rows, endT, recovered)
        val out = LinkedHashMap(m)
        out["done"] = true
        out["end_t"] = endT ?: rows.lastOrNull()?.tMs ?: m["start_t"]
        out.putAll(s.toMap())
        File(dir, META).writeText(MiniJson.write(out))
        cache?.let { c -> c.removeAll { it.id == s.id }; c += s }
        return s
    }

    private fun dirs() = root.listFiles()?.filter { it.isDirectory }?.sortedBy { it.name } ?: emptyList()

    companion object {
        const val META = "meta.json"
        fun readMeta(dir: File): Map<String, Any?>? = runCatching { MiniJson.parse(File(dir, META).readText()) }.getOrNull()
        fun readTrack(dir: File): List<TrackRow> =
            File(dir, "track.csv").takeIf { it.exists() }?.useLines { l -> l.drop(1).mapNotNull(TrackRow::parse).toList() } ?: emptyList()
    }
}
