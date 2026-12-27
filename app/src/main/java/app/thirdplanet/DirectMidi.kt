// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
package app.thirdplanet

import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbEndpoint
import android.hardware.usb.UsbInterface
import android.hardware.usb.UsbManager
import android.media.midi.MidiReceiver
import android.os.Process
import android.util.Log
import java.util.PriorityQueue
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

/**
 * The MIDI ports of a device whose audio we drive: Android has lost them with the audio side. A connection of its own, plain bulk
 * transfers. As a receiver it takes our MIDI output and writes every message at its time stamp, which keeps the clock steady.
 */
internal class DirectMidi private constructor(private val conn: UsbDeviceConnection, private val iface: UsbInterface, private val epIn: UsbEndpoint?, private val epOut: UsbEndpoint?,
                                              private val maxIn: Int, val cablesIn: Int, val cablesOut: Int, private val onDead: () -> Unit) : MidiReceiver() {
    private class Msg(val at: Long, val seq: Long, val b: ByteArray)
    @Volatile private var closed = false
    @Volatile var mode = 0
    private val lock = ReentrantLock(); private val wake = lock.newCondition(); private var seq = 0L
    private val queue = PriorityQueue<Msg>(64) { x, y -> if (x.at != y.at) x.at.compareTo(y.at) else x.seq.compareTo(y.seq) }
    private val reader = if (epIn == null) null else Thread({ read(epIn) }, "tp-usb-midi-in").apply { start() }
    private val writer = if (epOut == null) null else Thread({ write(epOut) }, "tp-usb-midi-out").apply { start() }

    override fun onSend(msg: ByteArray, offset: Int, count: Int, timestamp: Long) {
        if (closed || epOut == null || mode and 2 == 0 || count <= 0) return
        val at = if (timestamp == 0L) System.nanoTime() else timestamp; val b = msg.copyOfRange(offset, offset + count); lock.withLock { queue.add(Msg(at, seq++, b)); wake.signal() }
    }
    override fun onFlush() { lock.withLock { queue.clear() } }

    private fun read(ep: UsbEndpoint) {
        Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_AUDIO); val b = ByteArray(maxIn.coerceIn(64, 1024)); var bad = 0
        for (k in 0 until 64) if (closed || conn.bulkTransfer(ep, b, b.size, 5) <= 0) break          // written while nobody listened
        while (!closed) {
            val t0 = System.nanoTime(); val n = conn.bulkTransfer(ep, b, b.size, 100); val t = System.nanoTime()
            if (n > 0) { bad = 0; if (mode and 1 != 0) Native.usbMidiIn(b, n, t, SRC) }
            else if (n < 0 && t - t0 < 50_000_000L) { if (++bad >= 10) { dead("read"); return } } else bad = 0       // a failure that is faster than the time limit is no silence
        }
    }
    private fun write(ep: UsbEndpoint) {
        Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_AUDIO); val out = ByteArray(4096); var bad = 0
        while (!closed) {
            var n = 0
            lock.withLock {
                val head = queue.peek(); val now = System.nanoTime()
                if (head == null) wake.awaitNanos(200_000_000L) else if (head.at - now > EARLY) wake.awaitNanos(head.at - now - EARLY / 2)
                else while (true) {
                    val m = queue.peek() ?: break; if (m.at - now > EARLY || n + 4 * m.b.size * cablesOut > out.size) break
                    queue.poll(); if (m.b[0] == 0xF8.toByte() && now - m.at > 50_000_000L) continue                         // a late clock is worse than a missing one
                    for (c in 0 until cablesOut) n += Native.usbMidiPack(c, m.b, 0, m.b.size, out, n)
                }
            }
            if (n == 0) continue
            val t0 = System.nanoTime(); val sent = conn.bulkTransfer(ep, out, n, 100)
            if (sent >= 0) bad = 0 else if (System.nanoTime() - t0 < 50_000_000L && ++bad >= 10) { dead("write"); return }
        }
    }
    private fun dead(what: String) { if (!closed) { Log.w("thirdplanet", "usb midi: $what fails, link closed"); onDead() } }
    fun close() {
        if (closed) return
        closed = true; lock.withLock { wake.signalAll() }; reader?.join(500); writer?.join(500)
        runCatching { conn.releaseInterface(iface) }; runCatching { conn.close() }
    }

    companion object {
        const val SRC = 48                                     // sources 48..63 = the cables of this device
        private const val EARLY = 200_000L                     // one transfer takes about as long
        fun open(um: UsbManager, d: UsbDevice, raw: ByteArray, onDead: () -> Unit): DirectMidi? {
            val c = um.openDevice(d) ?: return null; val p = Native.usbMidiPort(c.fileDescriptor, raw); if (p == null) { c.close(); return null }
            val i = (0 until d.interfaceCount).map { d.getInterface(it) }.filter { it.id == p[0] }.minByOrNull { it.alternateSetting }; if (i == null) { c.close(); return null }
            fun ep(a: Int) = if (a == 0) null else (0 until i.endpointCount).map { i.getEndpoint(it) }.firstOrNull { it.address == a }
            val e1 = ep(p[1]); val e2 = ep(p[2]); if (e1 == null && e2 == null) { c.close(); return null }
            if (!c.claimInterface(i, true)) { c.close(); return null }
            Log.i("thirdplanet", "usb midi: interface ${p[0]}, ${p[5]} in, ${p[6]} out"); return DirectMidi(c, i, e1, e2, p[3], p[5], p[6], onDead)
        }
    }
}
