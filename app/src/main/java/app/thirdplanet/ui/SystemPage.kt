// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet.ui

import android.annotation.SuppressLint
import android.content.Context
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import app.thirdplanet.BuildConfig
import app.thirdplanet.Instrument
import app.thirdplanet.Midi
import app.thirdplanet.Native
import app.thirdplanet.Prefs
import app.thirdplanet.Snap
import app.thirdplanet.Store
import app.thirdplanet.Usb

/** What belongs to the phone: the sound's way out, MIDI devices and clock, sessions, licences. The one page that scrolls. */
@SuppressLint("ViewConstructor")
class SystemPage(c: Context, private val host: Host) : ScrollView(c), Follows {
    interface Host { fun saveAs(); fun export(name: String?); fun import(); fun fresh(); fun openSession(name: String); fun delete(name: String); fun licences(); fun privacy(); fun source() }

    private val list = object : LinearLayout(c) {
        override fun onMeasure(ws: Int, hs: Int) { val w = MeasureSpec.getSize(ws); val most = (680 * dp).toInt(); super.onMeasure(MeasureSpec.makeMeasureSpec(minOf(w, most), MeasureSpec.EXACTLY), hs) }
    }.apply { orientation = LinearLayout.VERTICAL }
    private val live = ArrayList<Follows>(); private val lines = ArrayList<Follows>(); private var turn = 0
    private val usb = column(); private val midi = column(); private val sessions = column()
    private var midiSeen: Any? = null; private var usbSeen: Any? = null; private var sessionsSeen: Any? = null
    private var numbers = IntArray(10); private var api = ""; private var asked = 0L

    init {
        isFillViewport = false; val pad = (8 * dp).toInt(); list.setPadding(pad, 0, pad, (24 * dp).toInt())
        addView(list, LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER_HORIZONTAL))
        head("SOUND"); line { sound() }
        row("Phone's buffer", options(listOf("Auto" to 0, "1" to 1, "2" to 2, "3" to 3, "4" to 4, "6" to 6), { Prefs.bursts }) { Prefs.bursts = it; Native.bursts(it) })
        head("USB AUDIO, DIRECT"); words("Plays straight to a USB audio interface, past Android's mixer. Android gets it back when you give it back or leave the app at rest.")
        list.addView(usb); row("USB buffer, ms", options(listOf("Auto" to 0, "5" to 5, "10" to 10, "20" to 20, "40" to 40), { Prefs.usbDepth }) { Prefs.usbDepth = it; Native.usbDepth(it) })
        head("MIDI"); line { clock() }; list.addView(midi)
        row("Follow a MIDI clock (Sync)", toggle({ Instrument.isOn("sync") }) { Instrument.toggle(Instrument.control("sync")) })
        row("Send MIDI clock", toggle({ Prefs.clockOut }) { Prefs.clockOut = !Prefs.clockOut; clockOptions() })
        words("Sync has the first word: while the app follows a clock, it sends none.")
        row("Clock in, later by", stepper({ Prefs.clockIn }) { Prefs.clockIn = it; clockOptions() }); row("Clock and notes out, later by", stepper({ Prefs.clockOutMs }) { Prefs.clockOutMs = it; clockOptions() })
        head("SESSIONS"); words("All ten pieces as you left them, mixer and settings included. The state is saved by itself; a session is a copy with a name.")
        flow(TextButton(c, "Save as…") { host.saveAs() }, TextButton(c, "Export…") { host.export(null) }, TextButton(c, "Import…") { host.import() }, TextButton(c, "Start afresh…") { host.fresh() }); list.addView(sessions)
        head("PHONE")
        row("Play on in the background", toggle({ Prefs.background }) { Prefs.background = !Prefs.background }); row("Start playing when opened", toggle({ Prefs.playOnOpen }) { Prefs.playOnOpen = !Prefs.playOnOpen }); row("Keep the screen on while playing", toggle({ Prefs.keepAwake }) { Prefs.keepAwake = !Prefs.keepAwake })
        head("ABOUT")
        words("Third Planet for Android ${BuildConfig.VERSION_NAME}. The engine and the instrument are NACHTFAHRT, by Cranky Man, for the M-VAVE FM-1; Third Planet is its port to the Akai MPC, by Dima Shostak, and this is the port of that port. Free software under the GNU GPL, version 3: you may share and change it under its terms. No warranty. The complete source of this version is at ${BuildConfig.SOURCE.removePrefix("https://")}")
        flow(TextButton(c, "Licences and authors") { host.licences() }, TextButton(c, "Source code") { host.source() }, TextButton(c, "Privacy") { host.privacy() })
    }

    private fun clockOptions() = Native.midiOptions(Prefs.clockOut, Prefs.clockIn, Prefs.clockOutMs)
    private fun sound(): String {
        val now = System.nanoTime(); if (now - asked > 400_000_000L) { asked = now; numbers = Native.audioNumbers(); api = Native.audioApi() }
        val n = numbers; if (n[0] == 0) return "No sound now"
        return "$api, ${n[4]} Hz${if (n[1] == 0 && n[3] != 0) ", exclusive" else ""}, buffer ${"%.1f".format(n[6] * 1000f / n[4].coerceAtLeast(1))} ms, heard after ${n[9] / 1000} ms, load ${Instrument.snap[Snap.LOAD] / 10}%" + if (n[7] >= 0) ", ${n[7]} underruns" else ""
    }
    private fun clock(): String {
        val bpm = "%.1f BPM".format(Instrument.snap[Snap.CLOCK_BPM] / 100f)
        return when (Instrument.snap[Snap.CLOCK]) { 0 -> "On its own tempo, $bpm"; 1 -> "Waiting for a MIDI clock"; 2 -> "Clock at $bpm. Press Start on the leader"; 3 -> "Clock at $bpm. Starts on the next bar"; 4 -> "Following, $bpm"; else -> "The clock is gone. Playing on at $bpm" }
    }

    override fun follow() {
        live.forEach { it.follow() }
        if (turn++ % 12 != 0) return                             // (texts and devices: five times a second)
        lines.forEach { it.follow() }
        val m = Midi.devices(); if (m != midiSeen) { midiSeen = m; showMidi(m) }
        val u = Usb.devices; if (u != usbSeen) { usbSeen = u; showUsb(u) }
        val s = Store.names(revision); if (s != sessionsSeen) { sessionsSeen = s; showSessions(s) }
    }
    private var revision = 0
    fun sessionsChanged() { revision++; turn = 0 }

    private fun showUsb(u: List<Usb.Entry>) {
        usb.removeAllViews(); if (u.isEmpty()) usb.addView(text("No USB audio interface is connected.", 13f, Theme.DIM))
        for (e in u) usb.addView(line2(e.name, when (e.state) { "running" -> "Playing on it: ${e.format}"; "asking" -> "Waiting for your answer to Android"; "failed" -> e.message; else -> "Android's for now" },
            if (e.state == "running" || e.state == "asking") TextButton(context, "Give back") { Usb.disconnect(e.id) } else TextButton(context, "Play on it") { Usb.connect(e.id) }))
    }
    private fun showMidi(m: List<Midi.Entry>) {
        midi.removeAllViews(); if (m.isEmpty()) midi.addView(text("No MIDI device is connected. Other apps find this one as “Third Planet”.", 13f, Theme.DIM))
        for (e in m) {
            val b = ArrayList<View>()
            if (e.hasIn) b.add(TextButton(context, "In", lit = { e.mode and 1 != 0 }, choice = true) { Midi.setMode(e.id, e.mode xor 1) }.also { it.contentDescription = "${e.name}, in" })
            if (e.hasOut) b.add(TextButton(context, "Out", lit = { e.mode and 2 != 0 }, choice = true) { Midi.setMode(e.id, e.mode xor 2) }.also { it.contentDescription = "${e.name}, out" })
            midi.addView(line2(e.name, if (e.direct) "With the USB interface" else if (e.open) "Connected" else if (e.mode == 0) "Not used" else "Not open", *b.toTypedArray()))
        }
    }
    private fun showSessions(s: List<String>) {
        sessions.removeAllViews()
        for (n in s) sessions.addView(line2(n, "", TextButton(context, "Open") { host.openSession(n) }.also { it.contentDescription = "Open $n" }, TextButton(context, "Export") { host.export(n) }.also { it.contentDescription = "Export $n" }, TextButton(context, "Delete") { host.delete(n) }.also { it.contentDescription = "Delete $n" }))
    }

    // ---- building blocks ----
    private fun column() = LinearLayout(context).apply { orientation = LinearLayout.VERTICAL }
    private fun text(s: String, size: Float, color: Int) = TextView(context).apply { text = s; textSize = size; setTextColor(color); typeface = Theme.medium; val p = (6 * dp).toInt(); setPadding(p, p / 2, p, p / 2) }
    private fun head(s: String) { list.addView(text(s, 13f, Theme.ACCENT).apply { typeface = Theme.bold; letterSpacing = 0.06f; setPadding(paddingLeft, (18 * dp).toInt(), paddingRight, (4 * dp).toInt()); if (android.os.Build.VERSION.SDK_INT >= 28) isAccessibilityHeading = true }) }
    private fun words(s: String) { list.addView(text(s, 13f, Theme.DIM)) }
    private fun line(f: () -> String) { val t = text("", 14f, Theme.CREAM); var was = ""; lines.add(object : Follows { override fun follow() { val n = f(); if (n != was) { was = n; t.text = n } } }); list.addView(t) }
    private fun row(s: String, vararg b: View) { list.addView(line2(s, "", *b)) }
    private fun flow(vararg b: View) { val g = Grid(context, b.toList(), if (b.size > 3 && resources.configuration.screenWidthDp < 480) 2 else b.size); val rows = if (b.size > 3 && resources.configuration.screenWidthDp < 480) 2 else 1; list.addView(g, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (rows * 50 * dp).toInt())) }
    private fun line2(a: String, b: String, vararg buttons: View): View {
        val r = LinearLayout(context); r.gravity = Gravity.CENTER_VERTICAL; r.minimumHeight = (50 * dp).toInt(); val t = column(); t.addView(text(a, 15f, Theme.CREAM)); if (b.isNotEmpty()) t.addView(text(b, 12f, Theme.DIM))
        r.addView(t, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)); for (x in buttons) r.addView(x, LinearLayout.LayoutParams(((x.tag as? Int ?: 76) * dp).toInt(), (46 * dp).toInt())); return r
    }
    private fun toggle(on: () -> Boolean, flip: () -> Unit): View {
        lateinit var b: TextButton; b = TextButton(context, if (on()) "On" else "Off", lit = on, choice = true) { flip(); b.words(if (on()) "On" else "Off") }
        live.add(object : Follows { var was = on(); override fun follow() { val n = on(); if (n != was) { was = n; b.words(if (n) "On" else "Off"); b.invalidate() } } }); return b
    }
    private fun options(o: List<Pair<String, Int>>, now: () -> Int, set: (Int) -> Unit): View { val g = Grid(context, o.map { (s, v) -> TextButton(context, s, 13f, { now() == v }, true) { set(v); invalidateAll() } }, o.size); g.tag = 44 * o.size; return g }
    private fun stepper(now: () -> Int, set: (Int) -> Unit): View {
        lateinit var v: LineView; v = LineView(context, 14f, Theme.CREAM, android.graphics.Paint.Align.CENTER) { "${now()} ms" }; live.add(v)
        return Grid(context, listOf(TextButton(context, "−", 20f) { set((now() - 1).coerceAtLeast(-100)) }.also { it.contentDescription = "Earlier" }, v, TextButton(context, "+", 20f) { set((now() + 1).coerceAtMost(100)) }.also { it.contentDescription = "Later" }), 3).also { it.tag = 190 }
    }
    private fun invalidateAll() { fun go(v: View) { v.invalidate(); if (v is ViewGroup) for (i in 0 until v.childCount) go(v.getChildAt(i)) }; go(list) }
}
