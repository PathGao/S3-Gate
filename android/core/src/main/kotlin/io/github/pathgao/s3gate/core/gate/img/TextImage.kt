package io.github.pathgao.s3gate.core.gate.img

/**
 * 'B' 文字图片（MotoNav 协议 2.14）：手机把中文画成 4 位灰度，分片发给仪表。
 *
 * ```
 * 偏移 长度 字段
 *  0    1   'B'
 *  1    1   栏 0–15（原版 0–11，S3 扩展 12–15）
 *  2    1   编号，每栏独立 +1 回绕
 *  3    1   第几片，0 起
 *  4    1   总片数 ≤ 32
 *  5    2   宽 u16 LE
 *  7    1   高 u8
 *  8    2   本片在整张图里的字节偏移 u16 LE
 * 10    …   数据
 * ```
 * 像素按行存，每行 (w+1)/2 字节，偶数列在高 4 位；0 透明，15 最亮。
 */
class Gray4(val w: Int, val h: Int, val data: ByteArray) {
    init { require(w in 1..65535 && h in 1..255 && data.size == bytes(w, h)) }

    companion object {
        fun bytes(w: Int, h: Int) = (w + 1) / 2 * h

        /** 从 0..255 的覆盖度（alpha）数组打包，[alpha] 按行，长度 w*h */
        fun pack(w: Int, h: Int, alpha: IntArray): Gray4 {
            require(alpha.size == w * h)
            val row = (w + 1) / 2
            val d = ByteArray(row * h)
            for (y in 0 until h) for (x in 0 until w) {
                val v = (alpha[y * w + x].coerceIn(0, 255) + 8) / 17   // 0..255 → 0..15，四舍五入
                val i = y * row + x / 2
                d[i] = (d[i].toInt() or if (x and 1 == 0) v shl 4 else v).toByte()
            }
            return Gray4(w, h, d)
        }

        /** 取一个像素 0..15（测试用） */
        fun px(g: Gray4, x: Int, y: Int): Int {
            val b = g.data[y * ((g.w + 1) / 2) + x / 2].toInt() and 0xFF
            return if (x and 1 == 0) b shr 4 else b and 0x0F
        }
    }
}

object TextImagePackets {
    const val HEADER = 10
    const val MAX_PARTS = 32
    /** 仪表一张图的上限（固件 MN_IMG_MAX，协议 6.R6 放宽到 16 KB） */
    const val MAX_BYTES = 16384

    /**
     * 分片。[mtu] 是协商到的 ATT MTU，单片数据 ≤ min(MTU-3, 500) - 10（协议 1.4）。
     * 图太大（> 16 KB 或 > 32 片）或 MTU 太小（数据 < 16 字节，协议 1.4 说这时不发文字图片）返回 null
     */
    fun split(slot: Int, id: Int, img: Gray4, mtu: Int): List<ByteArray>? {
        require(slot in 0..15)
        val per = minOf(mtu - 3, 500) - HEADER
        if (per < 16 || img.data.size > MAX_BYTES) return null
        val parts = (img.data.size + per - 1) / per
        if (parts > MAX_PARTS) return null
        return (0 until parts).map { p ->
            val off = p * per
            val n = minOf(per, img.data.size - off)
            ByteArray(HEADER + n).also { b ->
                b[0] = 'B'.code.toByte(); b[1] = slot.toByte(); b[2] = (id and 0xFF).toByte()
                b[3] = p.toByte(); b[4] = parts.toByte()
                b[5] = (img.w and 0xFF).toByte(); b[6] = (img.w shr 8).toByte(); b[7] = img.h.toByte()
                b[8] = (off and 0xFF).toByte(); b[9] = (off shr 8).toByte()
                System.arraycopy(img.data, off, b, HEADER, n)
            }
        }
    }

    /** 清空一栏：w = 0、h = 0、一片、无数据 */
    fun clear(slot: Int, id: Int): ByteArray = ByteArray(HEADER).also {
        it[0] = 'B'.code.toByte(); it[1] = slot.toByte(); it[2] = (id and 0xFF).toByte(); it[4] = 1
    }

    /**
     * 协议日志里的摘要（`--replay` 认这个格式，把文字重新画进这一栏）：
     * `[B <栏> <编号> <宽>x<高> "<文字>"]`，文字里 `"` 写成 `\"`、换行写成 `\n`；清空是 `[B <栏> <编号> clear]`
     */
    fun summary(slot: Int, id: Int, img: Gray4?, text: String): String =
        if (img == null) "[B $slot $id clear]"
        else "[B $slot $id ${img.w}x${img.h} \"" + text.replace("\"", "\\\"").replace("\n", "\\n") + "\"]"
}
