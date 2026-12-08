package io.github.pathgao.s3gate

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/** G11 闪退记录的格式：时间、版本、线程，整段堆栈带 cause；首页提示取异常那一行 */
class CrashLogTest {
    @Test fun format() {
        val e = IllegalStateException("路线为空", RuntimeException("里面的原因"))
        val s = CrashLog.format(0L, "main", e, "0.1.0")
        val lines = s.lines()
        assertTrue(lines[0].contains("版本 0.1.0") && lines[0].contains("线程 main"), lines[0])
        assertEquals("java.lang.IllegalStateException: 路线为空", lines[1])
        assertTrue(s.contains("Caused by: java.lang.RuntimeException: 里面的原因"))
        assertEquals("java.lang.IllegalStateException: 路线为空", CrashLog.headline(s))
    }

    /** V14：首页「知道了」按第一行认这一条，新的闪退（第一行时间不同）会重新在首页提示 */
    @Test fun stampIsFirstLine() {
        val a = CrashLog.format(0L, "main", RuntimeException("a"), "v")
        val b = CrashLog.format(60_000L, "main", RuntimeException("a"), "v")
        assertEquals(a.lines()[0], CrashLog.stamp(a))
        assertTrue(CrashLog.stamp(a) != CrashLog.stamp(b))
    }

    @Test fun capped() {
        val e = RuntimeException("x".repeat(40_000))
        assertEquals(16 * 1024, CrashLog.format(0L, "t", e, "v").length)
    }
}
