package io.github.pathgao.s3gate.link.ble

import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.async
import kotlinx.coroutines.launch
import kotlinx.coroutines.test.advanceTimeBy
import kotlinx.coroutines.test.runCurrent
import kotlinx.coroutines.test.runTest
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/** 假 GATT：记下发出的操作，回调由测试手动给（ANDROID 第 16 节 L4：手动推进各等待点）。 */
@OptIn(ExperimentalCoroutinesApi::class)
class GattQueueTest {
    private val started = ArrayList<String>()
    private fun op(name: String, result: () -> Int = { GattQueue.STARTED }): () -> Int = { started += name; result() }

    @Test fun secondOpWaitsForFirstCallback() = runTest {
        val q = GattQueue()
        val a = async { q.run(op("a")) }
        val b = async { q.run(op("b")) }
        runCurrent()
        assertEquals(listOf("a"), started)
        q.complete(0)
        runCurrent()
        assertEquals(listOf("a", "b"), started)
        q.complete(133)
        assertEquals(0, a.await()); assertEquals(133, b.await())
    }

    @Test fun busyIsRetriedAfter5ms() = runTest {
        val q = GattQueue()
        var calls = 0
        val r = async { q.run(op("w") { if (++calls < 3) GattQueue.BUSY else GattQueue.STARTED }) }
        runCurrent(); assertEquals(1, calls)
        advanceTimeBy(5); runCurrent(); assertEquals(2, calls)
        advanceTimeBy(5); runCurrent(); assertEquals(3, calls)
        q.complete(0)
        assertEquals(0, r.await())
    }

    @Test fun missingCallbackTimesOutAfter2s() = runTest {
        val q = GattQueue()
        val r = async { q.run(op("w")) }
        advanceTimeBy(1_999); runCurrent()
        assertFalse(r.isCompleted)
        advanceTimeBy(2); runCurrent()
        assertEquals(GattQueue.TIMEOUT, r.await())
    }

    @Test fun startErrorIsReturnedWithoutWaiting() = runTest {
        val q = GattQueue()
        assertEquals(257, q.run(op("w") { 257 }))
    }

    @Test fun lateCallbackOfTimedOutOpDoesNotCompleteTheNextOne() = runTest {
        val q = GattQueue()
        val first = async { q.run(op("a")) }
        advanceTimeBy(2_001); runCurrent()
        assertEquals(GattQueue.TIMEOUT, first.await())
        q.complete(0)   // 迟到的回调：此时没有在等的操作
        var second = -99
        launch { second = q.run(op("b")) }
        runCurrent()
        assertTrue(started == listOf("a", "b"))
        assertEquals(-99, second)
        q.complete(5)
        runCurrent()
        assertEquals(5, second)
    }
}
