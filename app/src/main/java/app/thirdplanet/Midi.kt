// SPDX-License-Identifier: GPL-3.0-only
// After Stuk8's, by Dima Shostak (docs/PROVENANCE.md).
package app.thirdplanet

import android.content.Context
import android.content.pm.PackageManager
import android.hardware.usb.UsbDevice
import android.media.midi.MidiDevice
import android.media.midi.MidiDeviceInfo
import android.media.midi.MidiDeviceService
import android.media.midi.MidiDeviceStatus
import android.media.midi.MidiInputPort
import android.media.midi.MidiManager
import android.media.midi.MidiOutputPort
import android.media.midi.MidiReceiver
import android.os.Handler
import android.os.Looper
import android.util.Log
import java.util.BitSet
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.locks.LockSupport

/**
 * All MIDI ports. USB devices (and Bluetooth ones another app has connected) are opened by themselves; the app is a MIDI
 * device too, for other apps on the phone. Each device has a mode, 0 off, 1 in, 2 out, 3 both, remembered by its name.
 * The main thread's, but for what comes in (a thread of Android's a port) and the thread that sends.
 */
object Midi {
    private const val TAG = "thirdplanet"
    const val MAKER = "Third Planet for Android"
    private class Open(val dev: MidiDevice, val ins: List<MidiOutputPort>, val srcs: List<Int>, val outs: List<MidiInputPort>)
    /** What comes in at one port, with its own parser in the host. */
    private class In(val src: Int) : MidiReceiver() {
        override fun onSend(msg: ByteArray, offset: Int, count: Int, timestamp: Long) { lastIn = System.nanoTime(); Native.midiIn(msg, offset, count, if (timestamp == 0L) lastIn else timestamp, src) }
    }
    private val open = HashMap<Int, Open>()
    private val pending = HashSet<Int>()
    private val sinks = CopyOnWriteArrayList<MidiReceiver>()
    private val sources = BitSet()                                // 1..47 ports, 0 the virtual device, 48..63 DirectMidi
    private val main = Handler(Looper.getMainLooper())
    private var mm: MidiManager? = null
    private var ctx: Context? = null
    @Volatile private var pump: Thread? = null
    /** For the lamps: when something last came in, went out (System.nanoTime). */
    @Volatile var lastIn = 0L; private set
    @Volatile var lastOut = 0L; private set
    var onChange: (() -> Unit)? = null

    // A device driven by Usb.kt. Its entry in Android's list stays there without a function, so the link stands in for it.
    @Volatile private var directNode: String? = null
    @Volatile private var directName = ""
    @Volatile private var direct: DirectMidi? = null
    private const val DIRECT_ID = -1

    val input: MidiReceiver = In(0)
    private val callback = object : MidiManager.DeviceCallback() {
        override fun onDeviceAdded(d: MidiDeviceInfo) { Log.i(TAG, "midi: ${name(d)} came"); auto(d); onChange?.invoke() }
        override fun onDeviceRemoved(d: MidiDeviceInfo) { Log.i(TAG, "midi: ${name(d)} went"); close(d.id); onChange?.invoke() }
    }

    fun start(c: Context) {
        ctx = c.applicationContext
        if (mm != null || !c.packageManager.hasSystemFeature(PackageManager.FEATURE_MIDI)) return
        val m = c.getSystemService(Context.MIDI_SERVICE) as? MidiManager ?: return
        mm = m
        @Suppress("DEPRECATION") m.registerDeviceCallback(callback, main)
        list().forEach { auto(it) }
    }

    @Suppress("DEPRECATION") private fun list(): List<MidiDeviceInfo> = mm?.devices?.toList() ?: emptyList()
    private fun prefs() = ctx!!.getSharedPreferences("midi", Context.MODE_PRIVATE)
    private fun name(d: MidiDeviceInfo): String = d.properties.getString(MidiDeviceInfo.PROPERTY_NAME) ?: d.properties.getString(MidiDeviceInfo.PROPERTY_PRODUCT) ?: "MIDI ${d.id}"
    private fun own(d: MidiDeviceInfo) = d.properties.getString(MidiDeviceInfo.PROPERTY_MANUFACTURER) == MAKER
    @Suppress("DEPRECATION") private fun node(d: MidiDeviceInfo): String? = d.properties.getParcelable<UsbDevice>(MidiDeviceInfo.PROPERTY_USB_DEVICE)?.deviceName
    private fun isDirect(d: MidiDeviceInfo) = directNode?.let { it == node(d) } ?: false
    private fun mode(name: String, virtual: Boolean) = prefs().getInt("mode:$name", if (virtual) 0 else 3)
    private fun mode(d: MidiDeviceInfo) = mode(name(d), d.type == MidiDeviceInfo.TYPE_VIRTUAL)      // (other apps' ports: only when asked for)
    private fun auto(d: MidiDeviceInfo) { if (!own(d) && !isDirect(d) && mode(d) != 0) connect(d) }

    private fun connect(d: MidiDeviceInfo) {
        if (open.containsKey(d.id) || !pending.add(d.id)) return
        mm?.openDevice(d, { dev ->
            pending.remove(d.id)
            if (dev == null) { Log.w(TAG, "midi: cannot open ${name(d)}"); return@openDevice }
            val m = mode(d)
            if (m == 0 || isDirect(d) || list().none { it.id == d.id }) { runCatching { dev.close() }; return@openDevice }      // (changed while Android was opening it)
            val outs = ArrayList<MidiInputPort>(); val ins = ArrayList<MidiOutputPort>(); val srcs = ArrayList<Int>()
            for (p in d.ports) {
                if (p.type == MidiDeviceInfo.PortInfo.TYPE_OUTPUT) { if (m and 1 != 0) dev.openOutputPort(p.portNumber)?.let { val s = source(); srcs.add(s); ins.add(it); it.connect(In(s)) } }
                else if (m and 2 != 0) dev.openInputPort(p.portNumber)?.let { outs.add(it) }
            }
            Log.i(TAG, "midi: ${name(d)} open, ${ins.size} in, ${outs.size} out")
            open[d.id] = Open(dev, ins, srcs, outs); outs.forEach { addSink(it) }; onChange?.invoke()
        }, main)
    }
    private fun source(): Int { val s = sources.nextClearBit(1).coerceAtMost(47); sources.set(s); return s }
    private fun close(id: Int) {
        val o = open.remove(id) ?: return
        o.outs.forEach { removeSink(it); quiet(it); runCatching { it.close() } }; o.ins.forEach { runCatching { it.close() } }; runCatching { o.dev.close() }
        o.srcs.forEach { sources.clear(it) }
        if (o.srcs.isNotEmpty()) Native.midiGone()
    }
    /** Nothing goes on sounding on a device we leave: its notes let go, its clock stopped. */
    private fun quiet(r: MidiReceiver) { runCatching { val b = ByteArray(13); for (ch in 0 until 4) { b[3 * ch] = (0xB0 or ch).toByte(); b[3 * ch + 1] = 123; b[3 * ch + 2] = 0 }; r.flush(); r.send(b, 0, 12); if (Prefs.clockOut) { b[12] = 0xFC.toByte(); r.send(b, 12, 1) } } }

    fun setMode(id: Int, mode: Int) {
        val d = list().firstOrNull { it.id == id }; val m = mode and 3; val isDir = if (d != null) isDirect(d) else id == DIRECT_ID && directNode != null
        val n = if (isDir) directName else if (d != null) name(d) else return
        prefs().edit().putInt("mode:$n", m).apply()
        if (isDir) { direct?.let { if (it.mode and 2 != 0 && m and 2 == 0) quiet(it); it.mode = m }; Native.midiGone() } else if (d != null) { close(id); if (m != 0) connect(d) }
        onChange?.invoke()
    }

    data class Entry(val id: Int, val name: String, val hasIn: Boolean, val hasOut: Boolean, val open: Boolean, val mode: Int, val direct: Boolean)
    fun devices(): List<Entry> {
        val a = ArrayList<Entry>(); if (ctx == null) return a
        val l = direct; var shown = false
        fun link(id: Int) { val m = mode(directName, false); a.add(Entry(id, directName, (l?.cablesIn ?: 0) > 0, (l?.cablesOut ?: 0) > 0, l != null && m != 0, m, true)); shown = true }
        for (d in list()) if (!own(d)) { if (isDirect(d)) { if (!shown) link(d.id) } else a.add(Entry(d.id, name(d), d.outputPortCount > 0, d.inputPortCount > 0, open.containsKey(d.id), mode(d), false)) }
        if (!shown && directNode != null && l != null) link(DIRECT_ID)
        return a
    }
    /** Something is there to hear from. */
    val hasInput get() = open.values.any { it.ins.isNotEmpty() } || direct?.let { it.cablesIn > 0 && it.mode and 1 != 0 } ?: false

    // ---- called by Usb.kt from its own thread ----
    /** The device is about to be taken: Android's port is closed, it would stay open without ever saying anything again. */
    fun directBegin(d: UsbDevice) {
        val known = list().firstOrNull { node(it) == d.deviceName }; directName = known?.let { name(it) } ?: listOfNotNull(d.manufacturerName, d.productName).joinToString(" ").ifBlank { "USB MIDI" }; directNode = d.deviceName
        main.post { list().filter { node(it) == d.deviceName }.forEach { close(it.id) }; onChange?.invoke() }
    }
    internal fun directLink(l: DirectMidi?) {
        direct?.let { removeSink(it) }; direct = l
        if (l != null) { l.mode = mode(directName, false); if (l.cablesOut > 0) addSink(l) } else Native.midiGone()
        main.post { onChange?.invoke() }
    }
    /** After the reset Android lists the device anew, which opens it as usual. The late look is for a device that kept its entry. */
    fun directEnd() { directLink(null); directNode = null; main.post { onChange?.invoke() }; main.postDelayed({ list().forEach { auto(it) } }, 1500) }

    // ---- sending ----
    @Synchronized fun addSink(r: MidiReceiver) {
        if (sinks.none { it === r }) sinks.add(r)
        Native.midiSinks(true)
        if (pump != null) return
        pump = Thread({
            android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_URGENT_AUDIO)
            val b = ByteArray(512); val t = LongArray(128)
            while (Native.midiPoll(b, t) > 0) Unit                 // (from before anyone listened)
            while (true) {
                val n = Native.midiPoll(b, t)
                for (i in 0 until n) for (s in sinks) runCatching { s.send(b, 4 * i + 1, b[4 * i].toInt(), t[i]) }
                // (what is sent carries its time and is sent ahead of it, so a look every few milliseconds is enough; with no sound nothing comes)
                val now = System.nanoTime(); if (n > 0) lastOut = now else LockSupport.parkNanos(if (now - lastOut < 1_000_000_000L) 1_000_000 else if (Native.audioAlive()) 4_000_000 else 30_000_000)
                if (sinks.isEmpty() && done()) return@Thread
            }
        }, "tp-midi-out").apply { isDaemon = true; start() }
    }
    @Synchronized fun removeSink(r: MidiReceiver) { sinks.removeAll { it === r }; if (sinks.isEmpty()) Native.midiSinks(false) }
    @Synchronized private fun done(): Boolean { if (sinks.isNotEmpty()) return false; pump = null; return true }
}

/** The app as a MIDI device for other apps on the phone. */
class VirtualMidi : MidiDeviceService() {
    private var played = false                                   // another app holds the port it plays us through
    override fun onGetInputPortReceivers(): Array<MidiReceiver> = arrayOf(Midi.input)
    override fun onDeviceStatusChanged(status: MidiDeviceStatus) {
        val p = status.isInputPortOpen(0); if (played && !p) Native.midiGone(); played = p
        val r = outputPortReceivers.firstOrNull() ?: return
        if (status.getOutputPortOpenCount(0) > 0) Midi.addSink(r) else Midi.removeSink(r)
    }
}
