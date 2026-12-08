package io.github.pathgao.s3gate.nav

import io.github.pathgao.s3gate.core.geo.Gcj
import io.github.pathgao.s3gate.core.geo.haversineM
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class AmapMappingTest {
    /** 高德 CameraType（11.3.100 jar 常量）→ 协议 `#c` 图标 */
    @Test fun cameraIcons() {
        assertEquals(2, NavEngineAmap.camIcon(0))   // 测速
        assertEquals(3, NavEngineAmap.camIcon(2))   // 闯红灯
        assertEquals(7, NavEngineAmap.camIcon(6))   // 非机动车道
        assertEquals(8, NavEngineAmap.camIcon(8)); assertEquals(9, NavEngineAmap.camIcon(9))
        assertEquals(0, NavEngineAmap.camIcon(99))
    }

    /** 高德回调里的 GCJ-02 进 NavEvent 前转回 WGS-84 */
    @Test fun gcjBackToWgs() {
        val (gLat, gLon) = Gcj.fromWgs(30.25, 120.16)
        val w = NavEngineAmap.wgs(gLat, gLon)
        assertTrue(haversineM(30.25, 120.16, w.lat, w.lon) < 0.01)
    }
}
