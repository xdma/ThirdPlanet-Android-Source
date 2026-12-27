// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import java.io.File
import java.util.concurrent.Executors

/**
 * The instrument's state on the phone. It is saved by itself: soon after a hand has changed something, now and then while it
 * changes by itself, and whenever the app is left. Files are written beside the old one, checked by their sum, and the one
 * before is kept; a state that brings the app down twice at its start is put aside. Main thread, but for the writing.
 */
object Store {
    private const val TAG = "thirdplanet"
    private const val HAND_MS = 1500L                    // after the last touch
    private const val SELF_MS = 15000L                   // while the piece changes by itself
    private const val STEADY_MS = 8000L                  // running this long, a start counts as good

    private lateinit var dir: File
    private lateinit var sessions: File
    private val auto get() = File(dir, "auto.tpa")
    private val starting get() = File(dir, "starting")
    private val io = Executors.newSingleThreadExecutor { Thread(it, "tp-store") }
    private val main = Handler(Looper.getMainLooper())
    private var saved: ByteArray? = null
    private var savedAt = 0L
    private var touches = 0
    private var touchedAt = 0L
    private var open = false

    /** What the start has to tell the player, once; null: nothing. */
    var notice: String? = null

    /** Gives the instrument its last state. Called once a process, before the sound starts. */
    fun start(c: Context) {
        if (open) return
        open = true; savedAt = SystemClock.uptimeMillis()
        dir = File(c.filesDir, "state").apply { mkdirs() }
        sessions = File(c.filesDir, "sessions").apply { mkdirs() }
        val falls = runCatching { starting.readText().trim().toInt() }.getOrDefault(0)
        runCatching { starting.writeText((falls + 1).toString()) }
        main.postDelayed({ starting.delete() }, STEADY_MS)
        val play = if (Prefs.playOnOpen) 1 else 0
        if (falls >= 2) {
            // Twice in a row the app did not live long enough: the state may be why.
            // Among the sessions it can be tried again, exported or deleted; so can the one before it.
            val name = "Put aside " + java.text.SimpleDateFormat("yyyy-MM-dd HH.mm.ss", java.util.Locale.ROOT).format(java.util.Date())
            File(auto.path + ".bak").renameTo(file("$name, the one before")); auto.renameTo(file(name))
            Log.w(TAG, "the last state is put aside after $falls starts that failed: $name")
            notice = "The app did not start twice in a row. The pieces start afresh; the last state is on the SYSTEM page, under Sessions."
            Native.load(null, play)
            return
        }
        val had = auto.exists()
        for (f in listOf(auto, File(auto.path + ".bak"))) {
            val b = read(f) ?: continue
            if (Native.load(b, play) == 0) {
                saved = b
                if (f != auto && had) notice = "The last state was damaged. The one before it is back."
                return
            }
            Log.w(TAG, "${f.name} is damaged (${b.size} bytes)")
        }
        if (had) notice = "The last state was damaged. The pieces start afresh."
        Native.load(null, play)
    }

    /** From the frame loop: looks whether there is something to save. */
    fun tick() {
        val now = SystemClock.uptimeMillis()
        if (Instrument.touches != touches) { touches = Instrument.touches; touchedAt = now }
        if ((touchedAt > savedAt && now - touchedAt > HAND_MS) || now - savedAt > SELF_MS) save()
    }

    /** Saves if anything differs from what is on the disk. */
    fun save() {
        val b = Native.session() ?: return                       // (no state yet: asked again with the next frame)
        savedAt = SystemClock.uptimeMillis()
        if (saved?.contentEquals(b) == true) return
        saved = b
        io.execute { if (!Native.write(auto.path, b, true)) { Log.w(TAG, "the state could not be saved"); main.post { saved = null } } }
    }
    /** Waits until everything is on the disk (the app is being left: this start has not failed). */
    fun flush() { starting.delete(); runCatching { io.submit {}.get(1500, java.util.concurrent.TimeUnit.MILLISECONDS) } }

    // ---- sessions with a name ----
    private var listed = -1; private var names: List<String> = emptyList()
    /** Newest first; read from the disk only when `revision` is another one. */
    fun names(revision: Int): List<String> { if (revision != listed) { listed = revision; names = names() }; return names }
    fun names(): List<String> = sessions.listFiles { f -> f.name.endsWith(".tpa") }?.sortedByDescending { it.lastModified() }?.map { it.name.removeSuffix(".tpa") } ?: emptyList()
    fun clean(name: String): String = name.trim().replace(Regex("[\\\\/:*?\"<>|\\p{Cntrl}]"), " ").trim().trimStart('.').take(48).trim()
    fun exists(name: String) = file(name).exists()
    fun saveAs(name: String): Boolean { val n = clean(name); val b = Native.session(); return n.isNotEmpty() && b != null && Native.write(file(n).path, b, false) }
    fun delete(name: String): Boolean = file(name).delete()
    fun open(name: String): Boolean = read(file(name))?.let { take(it) } ?: false
    fun bytes(name: String): ByteArray? = read(file(name))
    /** A state from a file, checked before anything changes. It goes on playing if it played. */
    fun take(b: ByteArray): Boolean {
        if (b.isEmpty() || b.size > MAX) return false
        repeat(20) { when (Native.load(b, if (Instrument.playing) 1 else 0)) { 0 -> { touchedAt = SystemClock.uptimeMillis(); return true }; 1 -> return false; else -> Thread.sleep(10) } }
        return false
    }
    fun fresh() { Native.load(null, if (Instrument.playing) 1 else 0); touchedAt = SystemClock.uptimeMillis() }

    private fun file(name: String) = File(sessions, "$name.tpa")
    private fun read(f: File): ByteArray? = runCatching { if (f.exists() && f.length() in 1..MAX) f.readBytes() else null }.getOrNull()
    const val MAX = 65536L
}
