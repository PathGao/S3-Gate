package io.github.pathgao.s3gate.gate

import java.io.File
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/** 打包的 dials.json（tools/export_dials.sh 导出）：C58 并进 C59 作配色，App 表盘列表（[DialCatalog.of] 只要 side=false）里没有它 */
class DialCatalogAssetTest {
    private val lines = File("src/main/assets/dials/dials.json").readLines().filter { it.contains("\"code\"") }
    private fun line(code: String) = lines.single { it.contains("\"code\": \"$code\"") }

    @Test fun c58HiddenC59FourPalettes() {
        val c58 = line("C58")
        assertTrue(c58.contains("\"side\": true") && c58.contains("\"hidden\": true"), c58)
        val c59 = line("C59")
        assertTrue(c59.contains("\"side\": false"), c59)
        assertTrue(c59.contains("\"palettes\": 4"), c59)
        assertEquals(70, lines.count { it.contains("\"mode\": 2,") && it.contains("\"side\": false") })
    }

    /** Beta 表盘（tools/dial_codes.json beta: true）并进了 dials.json：22 个（B01、B02 已转正），每个都写了缺什么，都是主表盘 */
    @Test fun betaMarked() {
        val beta = lines.filter { it.contains("\"beta\": true") }
        assertEquals(22, beta.size)
        assertTrue(beta.all { it.contains("\"beta_why\": \"") && it.contains("\"side\": false") }, beta.toString())
        assertTrue(line("C10").contains("\"beta_why\": \"四轮胎压\""))
        assertTrue(!line("C01").contains("\"beta\""))
        assertTrue(!line("B01").contains("\"beta\"") && !line("B02").contains("\"beta\""))
        assertTrue(lines.all { it.contains("\"group\": \"") })
    }
}
