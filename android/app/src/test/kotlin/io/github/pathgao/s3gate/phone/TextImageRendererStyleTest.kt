package io.github.pathgao.s3gate.phone

import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class TextImageRendererStyleTest {
    /** 路名栏：26 号粗体（自行车表盘自己缩到约 77%） */
    @Test fun roadStyle() {
        assertEquals(TextImageRenderer.Style(290, 26f, 18f, bold = true), TextImageRenderer.style(MotoNav.Slot.ROAD))
    }

    /** C59 路口放大的路名栏单独画：34 号粗体加描边、最宽 160、不缩字号；别的表盘、别的栏照旧 */
    @Test fun junctionRoad() {
        val j = TextImageRenderer.style(MotoNav.Slot.ROAD, "C59")
        assertEquals(TextImageRenderer.Style(160, 34f, 26f, lines = 2, bold = true, stroke = 1.2f, road = true), j)
        for (d in listOf(null, "C58", "M04", "M01", "B08"))
            assertEquals(TextImageRenderer.style(MotoNav.Slot.ROAD), TextImageRenderer.style(MotoNav.Slot.ROAD, d))
        assertEquals(TextImageRenderer.style(MotoNav.Slot.BOTTOM), TextImageRenderer.style(MotoNav.Slot.BOTTOM, "C59"))
    }

    // 假的量宽：汉字和「…」1 个字号宽，字母数字 0.55，空格 0.3，再加描边 2 像素（单元测试里没有真字体）
    private fun w(t: String, size: Float) = t.sumOf { c ->
        when { c == ' ' -> 0.3; c.code < 128 -> 0.55; else -> 1.0 }
    } .toFloat() * size + 2
    private val sizes = (34 downTo 26).map { it.toFloat() }
    private fun lines(n: String) = TextImageRenderer.roadLines(n, 160, sizes, ::w)

    /** C59 长路名两行（O3）：一行放得下就一行；放不下两行同字号，从 34 往下试到 26；断在路名词后面、两行尽量一样长；26 号还放不下第二行截断 */
    @Test fun roadLinesRule() {
        assertEquals(34f to listOf("解放路"), lines("解放路"))                          // 3 字一行
        assertEquals(34f to listOf("中山北路"), lines("中山北路"))                      // 4 字 34×4+2=138，一行
        assertEquals(34f to listOf("中关村", "大街"), lines("中关村大街"))               // 5 字：没有路名词结尾的断点能用（「大街」在末尾），按字数最接近、第一行长
        // 8 字：断在「大街」后面，第一行 6 字要 26 号才放下；宁可字小也不拆成「中关村南 / 大街辅路」
        assertEquals(26f to listOf("中关村南大街", "辅路"), lines("中关村南大街辅路"))
        assertEquals(34f to listOf("京藏高速", "公路辅路"), lines("京藏高速公路辅路"))   // 「高速」后 34 号放得下，「公路」后要 26 号，取字号大的
        // 12 字：路名词断点（「高速」后 8 字、「公路」后 10 字）怎么都放不下，按字数平分 6 + 6，26 号放得下
        assertEquals(26f to listOf("首都机场第二", "高速公路辅路"), lines("首都机场第二高速公路辅路"))
        // 「北京市海淀区中关村南大街辅路」先去行政区前缀，剩 8 字
        val long = TextImageRenderer.text(MotoNav.Slot.ROAD, "C59", "进入 北京市海淀区中关村南大街辅路")
        assertEquals(26f to listOf("中关村南大街", "辅路"), lines(long))
        // 每一档字号：没有路名词时，每行 n 字停在 n×size+2 ≤ 160 的最大号上（4 字 34 号见上面「京藏高速」）
        assertEquals(31f to listOf("一二三四五", "六七八九十"), lines("一二三四五六七八九十"))          // 5 字：31×5+2=157
        assertEquals(26f to listOf("一二三四五六", "七八九十甲乙"), lines("一二三四五六七八九十甲乙"))   // 6 字：26×6+2=158
        // 26 号两行也放不下：第一行放满 6 字，第二行截断加「…」（5 字 + … = 158）
        assertEquals(26f to listOf("一二三四五六", "七八九十甲…"), lines("一二三四五六七八九十甲乙丙丁"))
        // 字母数字不拆：「G6」整体在一行
        val g = lines("京藏高速G6辅路连接线")
        assertTrue(g.second.none { it.endsWith("G") }, g.toString())
    }

    /** C59 只发路名：去掉「进入 」「沿 … 直行」；别的表盘原样 */
    @Test fun junctionRoadText() {
        assertEquals("中山北路", TextImageRenderer.text(MotoNav.Slot.ROAD, "C59", "进入 中山北路"))
        assertEquals("解放路", TextImageRenderer.text(MotoNav.Slot.ROAD, "C59", "沿 解放路 直行"))
        assertEquals("进入 中山北路", TextImageRenderer.text(MotoNav.Slot.ROAD, "C58", "进入 中山北路"))
        assertEquals("进入 中山北路", TextImageRenderer.text(MotoNav.Slot.ROAD, null, "进入 中山北路"))
        assertEquals("进入 中山北路", TextImageRenderer.text(MotoNav.Slot.BOTTOM, "C59", "进入 中山北路"))
    }

    /** 行政区前缀先去掉再截断（只 C59）；路名本身带「区」「市」的不动 */
    @Test fun dropAdminPrefix() {
        assertEquals("中关村南大街辅路", TextImageRenderer.text(MotoNav.Slot.ROAD, "C59", "进入 北京市海淀区中关村南大街辅路"))
        assertEquals("天河路", TextImageRenderer.dropAdmin("广东省广州市天河区天河路"))
        assertEquals("南京路", TextImageRenderer.dropAdmin("上海市南京路"))
        assertEquals("解放大道", TextImageRenderer.dropAdmin("湖北省武汉市解放大道"))
        assertEquals("人民路", TextImageRenderer.dropAdmin("新疆维吾尔自治区乌鲁木齐市人民路"))
        assertEquals("新区大道", TextImageRenderer.dropAdmin("新区大道"))      // 剩「大道」2 个字，不去
        assertEquals("市府路", TextImageRenderer.dropAdmin("市府路"))          // 「市」前面没字，不算前缀
        assertEquals("中山北路", TextImageRenderer.dropAdmin("中山北路"))
        assertEquals("滨江区块路", TextImageRenderer.dropAdmin("滨江区块路"))   // 剩「块路」2 个字，不去
        assertEquals("进入 北京市海淀区中关村南大街辅路", TextImageRenderer.text(MotoNav.Slot.ROAD, "C58", "进入 北京市海淀区中关村南大街辅路"))
    }
}
