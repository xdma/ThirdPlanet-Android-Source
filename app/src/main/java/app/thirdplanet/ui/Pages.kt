// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet.ui

import android.content.Context
import android.graphics.Canvas
import android.view.View
import android.view.accessibility.AccessibilityNodeInfo
import app.thirdplanet.Control
import app.thirdplanet.Instrument
import app.thirdplanet.Native
import app.thirdplanet.Snap
import kotlin.math.min

/** Third Planet's pages, in its order and with its controls (native/third-planet/ui.json), and one for the phone. */
class Pages(private val c: Context, private val open: (Control) -> Unit, private val go: (Int) -> Unit, private val export: () -> Unit) {
    companion object {
        val NAMES = listOf("SKY", "PLAY", "LAYERS", "DRONE", "SEQ", "LEAD", "SEQ 2", "PATTERN", "ATMOS", "SPACE", "CHORDS", "SYSTEM")
        const val CHORDS = 10; const val SYSTEM = 11
    }
    private fun v(id: String, title: String? = null, flat: Boolean = false): View { val q = Instrument.control(id); return ValueCell(c, q, title ?: q.name, flat).also { it.onOpen = open } }
    private fun s(id: String, title: String? = null, hot: Boolean = false, on: String = "ON", off: String = "OFF"): View { val q = Instrument.control(id); return SwitchCell(c, q, title ?: q.name, hot, on, off) }
    private fun a(id: String, title: String? = null, note: String = ""): View { val q = Instrument.control(id); return if (id == "export_chords") ActionCell(c, q, title ?: q.name, note, export) else ActionCell(c, q, title ?: q.name, note) }
    private fun values(vararg ids: String) = ids.map { v(it) }

    fun make(page: Int): View = when (page) {
        0 -> sky()
        1 -> Grid(c, listOf(s("play", on = "PLAYING", off = "RESTING"), s("hold", hot = true), s("lock"), s("sync", on = "FOLLOWS MIDI", off = "OWN TEMPO"),
            a("next_chord", note = "on the bar"), a("new_chords", note = "a new walk"), a("shake_all", note = "every layer"), a("forget", note = "the Lead's ideas"), a("reset_piece", note = "as it came"),
            v("keymode"), v("pad_base"), v("drone_out"), v("seq_out"), v("lead_out"), v("seq2_out")))
        2 -> layers()
        3 -> Grid(c, listOf(v("lvl_drone", "Level"), s("mute_drone", "Mute")) + values("drone_voice", "drone_out", "pedal", "drone_reso", "phaser", "drone_colour", "drone_attack", "drone_release", "drone_reverb", "drone_echo", "drone_width", "drone_time", "drone_rate", "drone_intro"))
        4 -> Grid(c, listOf(v("lvl_seq", "Level"), s("mute_seq", "Mute")) + values("seq_voice", "seq_out", "density", "seq_oct", "seq_len", "seq_grid", "seq_cutoff", "seq_decay", "seq_reverb", "seq_echo", "repeat_a", "repeat_a_time", "repeat_b", "repeat_b_time", "sweep", "seq_time", "seq_rate", "seq_intro"))
        5 -> Grid(c, listOf(v("lvl_lead", "Level"), s("mute_lead", "Mute")) + values("lead_voice", "lead_out", "phrases", "lead_oct", "glide", "vibrato", "lead_tone", "lead_attack", "lead_reverb", "lead_echo", "lead_width", "lead_time", "lead_rate", "lead_intro"))
        6 -> Grid(c, listOf(v("lvl_seq2", "Level"), s("mute_seq2", "Mute")) + values("seq2_voice", "seq2_out", "seq2_chance", "seq2_oct", "seq2_len", "seq2_cutoff", "seq2_decay", "seq2_reverb", "seq2_echo", "seq2_width", "seq2_time", "seq2_rate", "seq2_intro"))
        7 -> pattern()
        8 -> Grid(c, listOf(v("lvl_atmos", "Level"), s("mute_atmos", "Mute")) + values("atmos_type", "atmos_density", "atmos_spread", "atmos_drift", "atmos_air", "atmos_colour", "atmos_ring", "atmos_reverb", "atmos_echo", "atmos_width", "atmos_time", "atmos_rate", "atmos_intro"))
        9 -> Grid(c, values("echo", "echo_time", "feedback", "reverb", "echo_blur", "echo_tone", "echo_width", "plate_size", "lead_in", "bridge", "arc", "memory", "transpose", "tune"))
        10 -> chords()
        else -> error("page $page")
    }

    /** The chart, and under it the sixteen main controls: text alone, so that the chart has the room. */
    private fun sky(): View {
        val chart = SkyView(c) { i -> Instrument.set("chord_slot", i); go(CHORDS) }
        val strip = listOf("filter", "evolve", "motion", "drift", "energy", "wet", "sweep", "volume", "lvl_drone", "lvl_seq", "lvl_lead", "lvl_seq2", "piece", "tempo", "root", "mode")
            .map { v(it, when (it) { "lvl_seq" -> "Seq"; "lvl_seq2" -> "Seq 2"; else -> null }, true) }
        return Board(c) { w, h ->
            val d = resources.displayMetrics.density; val k = if (w >= 700 * d) 16 else if (w >= 440 * d) 8 else if (h > 330 * d) 4 else 8; val rows = 16 / k
            val ch = min(48 * d, h * 0.42f / rows).toInt(); val top = h - rows * ch
            chart.put(0, 0, w, top); strip.forEachIndexed { i, q -> val x = i % k; q.put(w * x / k, top + ch * (i / k), w * (x + 1) / k - w * x / k, ch) }
        }.also { b -> b.addView(chart); strip.forEach { b.addView(it) } }
    }

    /** A column a layer: level, mute, solo, nudge, shake, out. */
    private fun layers(): View {
        val col = listOf("drone", "seq", "lead", "seq2", "atmos", "space"); val name = listOf("DRONE", "SEQ", "LEAD", "SEQ 2", "ATMOS", "SPACE")
        val long = listOf("Drone", "Seq", "Lead", "Seq 2", "Atmos", "Space")
        class Head(val i: Int) : View(c), Follows {
            private var act = 0f; private var heard = true
            init { contentDescription = name[i] }
            override fun follow() { if (i > 4) return; val a = Instrument.snap[Snap.ACT + i] / 1000f; val h = Instrument.snap[Snap.HEARD + i] != 0; if (kotlin.math.abs(a - act) > 0.004f || h != heard) { act += (a - act) * 0.4f; heard = h; invalidate() } }
            override fun onDraw(g: Canvas) {
                val d = dp; val low = height < 26 * d; g.label(name[i], width / 2f, height * (if (low) 0.5f else 0.42f), 13f * sp, if (heard) Theme.CREAM else Theme.FAINT, Theme.bold, max = width - 4 * d)
                val p = Theme.stroke; p.strokeWidth = 2.5f * d; p.color = Theme.LINE; val y = height - (if (low) 2 else 7) * d; val x0 = 10 * d; val x1 = width - 10 * d; g.drawLine(x0, y, x1, y, p); if (i < 5 && heard && act > 0.01f) { p.color = Theme.ACCENT; g.drawLine(x0, y, x0 + (x1 - x0) * act.coerceAtMost(1f), y, p) }
            }
        }
        // (a screen reader hears whole names: "Mute Drone", not six times "Mute")
        fun named(q: View, s: String) = q.also { (it as Cell).spoken = s }
        val rows: List<List<View?>> = listOf(
            List(6) { Head(it) },
            listOf("lvl_drone", "lvl_seq", "lvl_lead", "lvl_seq2", "lvl_atmos", "echo").mapIndexed { i, id -> named(v(id, if (i == 5) "Echo" else "Level"), if (i == 5) "Echo" else "Level ${long[i]}") },
            List(6) { if (it < 5) named(s("mute_${col[it]}", "Mute", on = "MUTED", off = " "), "Mute ${long[it]}") else null },
            List(6) { if (it < 5) named(s("solo_${col[it]}", "Solo", true, "SOLO", " "), "Solo ${long[it]}") else null },
            List(6) { named(a("nudge_${col[it]}", "Nudge"), "Nudge ${long[it]}") },
            List(6) { named(a("shake_${col[it]}", "Shake"), "Shake ${long[it]}") },
            List(6) { if (it < 4) named(v("${col[it]}_out", "Out"), "Out ${long[it]}") else null })
        return Board(c) { w, h ->
            val part = if (h < 300 * resources.displayMetrics.density) floatArrayOf(0.62f, 1.6f, 0.9f, 0.9f, 0.9f, 0.9f, 1.15f) else floatArrayOf(0.62f, 1.35f, 1f, 1f, 1f, 1f, 1.1f)
            val sum = part.sum(); var y = 0f
            rows.forEachIndexed { r, row -> val rh = h * part[r] / sum; row.forEachIndexed { i, q -> q?.put(w * i / 6, y.toInt(), w * (i + 1) / 6 - w * i / 6, (y + rh).toInt() - y.toInt()) }; y += rh }
        }.also { b -> rows.forEach { row -> row.forEach { q -> if (q != null) b.addView(q) } } }
    }

    /** The lane's sixteen steps with their accents. */
    private fun pattern(): View {
        val top = Grid(c, values("lane", "seq_play", "accent", "lane_chance"), 4)
        val seq = { val l = Instrument.value("lane"); if (l == 1 || l == 3) 1 else 0 }                       // (Steps, Steps 2, Octaves, Octaves 2, Skips)
        val at = { Instrument.snap[Snap.STEP0 + seq()] }; val len = { Instrument.value(if (seq() == 1) "seq2_len" else "seq_len") }
        val steps = List(16) { StepCell(c, Instrument.control("step${it + 1}"), it, false, at, len) }; val acc = List(16) { StepCell(c, Instrument.control("accent${it + 1}"), it, true, at, len) }
        val note = LineView(c, 12f, Theme.DIM) { if (Instrument.value("seq_play") == 0) "Auto: these are the steps it plays now. Touch one to write from here." else "Pattern: played as written. Set Pattern to Auto to let it grow again." }
        return Board(c) { w, h ->
            val d = resources.displayMetrics.density; val th = min(96 * d, h * 0.3f).toInt(); val nh = (22 * d).toInt(); top.put(0, 0, w, th); note.put(0, th, w, nh)
            val k = if (w > 620 * d) 16 else if (h - th - nh > 312 * d) 4 else 8; val r = 16 / k; val rh = min((h - th - nh) / r.toFloat(), 120 * d); val sh = rh * 0.66f; val y0 = th + nh + (h - th - nh - rh * r) / 2
            for (i in 0 until 16) { val x = i % k; val x0 = w * x / k; val cw = w * (x + 1) / k - x0; val y = (y0 + rh * (i / k)).toInt(); steps[i].put(x0, y, cw, sh.toInt()); acc[i].put(x0, y + sh.toInt(), cw, (rh - sh - 4 * d).toInt()) }
        }.also { b -> b.addView(top); b.addView(note); steps.forEach { b.addView(it) }; acc.forEach { b.addView(it) } }
    }

    /** The eight slots, the one being edited, how they play. */
    private fun chords(): View {
        class Slot(val i: Int) : View(c), Follows {
            private var state = -1; private var code = -1; private var now = false; private var mine = false; private var name = "-"
            init { isFocusable = true; setOnClickListener { Instrument.set("chord_slot", i); follow() } }
            override fun follow() {
                val s = Instrument.snap; val st = s[Snap.SLOT + i]; val k = s[Snap.SLOT_CHORD + i]; val n = s[Snap.PROG_POS] == i; val m = Instrument.value("chord_slot") == i
                if (st != state || k != code || n != now || m != mine) { state = st; code = k; now = n; mine = m; name = if (st == 0) "-" else Native.chord(k); invalidate() }
            }
            override fun onInitializeAccessibilityNodeInfo(q: AccessibilityNodeInfo) { super.onInitializeAccessibilityNodeInfo(q); follow(); q.className = "android.widget.Button"; q.contentDescription = "Chord slot ${i + 1}, ${if (state == 0) "gap" else name}"; q.isCheckable = true; q.isChecked = mine }
            override fun onDraw(g: Canvas) {
                val d = dp; val e = 3 * d; val f = Theme.fill; f.color = if (mine) Theme.CREAM else Theme.PANEL; g.drawRoundRect(e, e, width - e, height - e, 9 * d, 9 * d, f)
                if (state == 2 && !mine) { Theme.stroke.color = Theme.DIM; Theme.stroke.strokeWidth = d; g.drawRoundRect(e, e, width - e, height - e, 9 * d, 9 * d, Theme.stroke) }
                val ink = if (mine) Theme.GROUND else if (state == 0) Theme.FAINT else Theme.CREAM
                g.label(name, width / 2f, height / 2f, 17f * sp, ink, Theme.bold, max = width - 12 * d); g.label("${i + 1}", 12 * d, 15 * d, 10f * sp, if (mine) Theme.GROUND else Theme.DIM)
                if (height > 52 * d) g.label(if (state == 2) "YOURS" else if (state == 1) "WALK" else "GAP", width / 2f, height - 14 * d, 9f * sp, if (mine) Theme.GROUND else Theme.FAINT, Theme.semibold)
                if (now) { f.color = Theme.ACCENT; g.drawCircle(width - 12 * d, 14 * d, 4 * d, f) }
                if (isFocused && !isInTouchMode) { Theme.stroke.color = Theme.ACCENT; Theme.stroke.strokeWidth = 2 * d; g.drawRoundRect(e, e, width - e, height - e, 9 * d, 9 * d, Theme.stroke) }
            }
        }
        val slots = List(8) { Slot(it) }
        val rest = Grid(c, values("chord_root", "chord_kind", "chord_type", "chord_play", "walk", "drift") + listOf(a("next_chord", note = "on the bar"), a("new_chords", note = "a new walk"), a("export_chords", note = "MPC progression")))
        return Board(c) { w, h ->
            val d = resources.displayMetrics.density; val k = if (w > 560 * d) 8 else 4; val r = 8 / k; val sh = min(84 * d, h * 0.42f / r).toInt()
            slots.forEachIndexed { i, q -> val x = i % k; q.put(w * x / k, sh * (i / k), w * (x + 1) / k - w * x / k, sh) }; rest.put(0, sh * r, w, h - sh * r)
        }.also { b -> slots.forEach { b.addView(it) }; b.addView(rest) }
    }
}
