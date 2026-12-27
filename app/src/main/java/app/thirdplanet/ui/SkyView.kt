// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet.ui

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.os.SystemClock
import android.view.HapticFeedbackConstants
import android.view.View
import android.view.accessibility.AccessibilityNodeInfo
import app.thirdplanet.Instrument
import app.thirdplanet.Native
import app.thirdplanet.Snap
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * The piece as a star chart, after Third Planet's SKY page: the chord on its disc with the ring that fills towards the next one,
 * the notes of both sequences in orbit, the eight chord slots as a constellation, a planet a layer.
 * It can be played with: a planet mutes its layer (held: solo), a star opens its slot, the disc holds the chord.
 */
class SkyView(c: Context, private val openSlot: (Int) -> Unit) : Board(c), Follows {
    /** A place to touch on the chart, and what a screen reader finds there. */
    private inner class Spot(c: Context, val says: () -> String, act: () -> Unit, long: (() -> Unit)? = null) : View(c) {
        init {
            isFocusable = true; importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_YES
            setOnClickListener { act(); performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK) }
            if (long != null) setOnLongClickListener { long(); true }
        }
        override fun onInitializeAccessibilityNodeInfo(i: AccessibilityNodeInfo) { super.onInitializeAccessibilityNodeInfo(i); i.className = "android.widget.Button"; i.contentDescription = says() }
    }
    private class Mote { var born = 0L; var angle = 0f; var orbit = 0; var small = false }

    private val s get() = Instrument.snap
    private val stars = List(8) { i -> Spot(c, { "Chord slot ${i + 1}, ${slotName(i)}" }, { openSlot(i) }) }
    private val planets = List(5) { i -> Spot(c, { "${LAYERS[i]}, ${if (s[Snap.HEARD + i] != 0) "heard" else "silent"}" }, { Instrument.toggle(Instrument.control(MUTE[i])) }, { Instrument.toggle(Instrument.control(SOLO[i])) }) }
    private val disc = Spot(c, { "Chord ${Native.chord(s[Snap.CHORD])}, hold ${if (s[Snap.HELD] != 0) "on" else "off"}" }, { Instrument.toggle(Instrument.control("hold")) })

    // the field of stars: another one for each piece, always the same
    private var piece = -1
    private val fx = FloatArray(FIELD); private val fy = FloatArray(FIELD); private val fr = FloatArray(FIELD); private val fa = FloatArray(FIELD); private val fp = FloatArray(FIELD)
    private val jitter = FloatArray(8)
    private val px = FloatArray(8); private val py = FloatArray(8)
    private val motes = Array(64) { Mote() }; private var next = 0
    private val hits = IntArray(4); private var first = true
    private val act = FloatArray(5)
    private val names = Array(8) { "" }; private val codes = IntArray(8) { -1 }
    private var chordCode = -1; private var chord = ""; private var nextCode = -1; private var nextChord = ""
    private val log = Array(3) { "" }; private val serial = IntArray(3) { -1 }; private var freshAt = 0L
    private var turn = 0f; private var last = 0L
    // the chart's places, set by arrange()
    private var wide = false; private var cx = 0f; private var cy = 0f; private var radius = 0f; private var topX = 0f; private var topW = 0f; private var topY = 0f; private var topH = 0f
    private val plx = FloatArray(5); private val ply = FloatArray(5); private var plr = 0f; private var logY = 0f; private var logN = 0

    init { setWillNotDraw(false); (stars + planets + disc).forEach { addView(it) } }

    private fun slotName(i: Int) = if (s[Snap.SLOT + i] == 0) "gap" else Native.chord(s[Snap.SLOT_CHORD + i])

    override fun arrange(w: Int, h: Int) {
        val d = dp; wide = w > h * 1.15f && w > 480 * d
        if (wide) {
            val left = 0.24f * w; val right = 0.13f * w; topX = left + 20 * d; topW = w - left - right - 40 * d; topH = min(h * 0.17f, 104 * d); topY = 22 * d + topH * 0.34f
            radius = min((h - topY - topH) / 2 / 1.75f, topW / 2 / 1.9f); cx = topX + topW / 2; cy = topY + topH + (h - topY - topH) / 2 + 2 * d
            plr = min(h / 5 * 0.3f, 24 * d); for (i in 0 until 5) { plx[i] = w - right + plr + 2 * d; ply[i] = h * (i + 0.5f) / 5 }
        } else {
            topX = 26 * d; topW = w - 52 * d; topY = 66 * d; topH = (h * 0.13f).coerceIn(20 * d, 70 * d)
            plr = min(w / 5 * 0.24f, 17 * d); val row = plr * 2 + 22 * d; for (i in 0 until 5) { plx[i] = w * (i + 0.5f) / 5; ply[i] = h - row + plr + 3 * d }
            logN = if (h > 400 * d) 3 else if (h > 270 * d) 1 else 0; logY = h - row - logN * 15 * d
            val y0 = topY + topH + 6 * d; radius = min((logY - y0) / 2 / 1.62f, w / 2 / 1.7f); cx = w / 2f; cy = (y0 + logY) / 2
            if (radius < 34 * d) {                                  // a low chart: the planets go beside the disc instead of under it
                radius = min((h - y0) / 2 / 1.62f, w * 0.13f); cy = (y0 + h) / 2; logN = 0; val side = w / 2f - radius * 1.72f
                for (i in 0 until 5) { plx[i] = if (i < 2) side * (i + 0.5f) / 2 else w - side + side * (i - 1.5f) / 3; ply[i] = cy - 6 * d }; plr = min(plr, side / 6 - 2 * d)
            }
        }
        place(); val t = (46 * d).toInt()
        stars.forEachIndexed { i, v -> val sw = (topW / 7.4f).toInt().coerceAtLeast((30 * d).toInt()); v.put((px[i] - sw / 2).toInt(), (py[i] - t * 0.6f).toInt(), sw, t) }
        planets.forEachIndexed { i, v -> val pw = if (wide) (w * 0.13f).toInt() else (plx[4] - plx[3]).toInt(); val ph = if (wide) h / 5 else (plr * 2 + 22 * d).toInt(); v.put(if (wide) (plx[i] - plr - 2 * d).toInt() else (plx[i] - pw / 2).toInt(), if (wide) h * i / 5 else (ply[i] - plr - 3 * d).toInt(), pw, ph) }
        val r = radius.toInt(); disc.put((cx - r).toInt(), (cy - r).toInt(), 2 * r, 2 * r)
    }
    private fun place() { for (i in 0 until 8) { val u = i / 7f; px[i] = topX + topW * u; py[i] = topY + topH * (0.9f - 0.8f * sin(PI.toFloat() * u)) + jitter[i] * topH * 0.42f } }
    private fun sow(p: Int) {
        val r = java.util.Random(4711L + 97 * p)
        for (i in 0 until FIELD) { fx[i] = r.nextFloat(); fy[i] = r.nextFloat(); fr[i] = 0.4f + r.nextFloat() * r.nextFloat() * 1.1f; fa[i] = 0.15f + r.nextFloat() * 0.5f; fp[i] = r.nextFloat() * 6.28f }
        for (i in 0 until 8) jitter[i] = r.nextFloat() * 2 - 1
        place(); if (width > 0) requestLayout()
    }

    override fun follow() {
        val now = SystemClock.uptimeMillis(); val p = Instrument.value("piece"); if (p != piece) { piece = p; sow(p) }
        for (q in 0 until 2) for (k in 0 until 2) {                                      // new notes, new repeats: into orbit
            val v = s[(if (k == 0) Snap.HITS0 else Snap.REPS0) + q]; val n = v - hits[2 * k + q]; hits[2 * k + q] = v
            if (!first && n in 1..8) { val m = motes[next++ and 63]; m.born = now; m.orbit = q; m.small = k == 1; m.angle = s[Snap.STEP0 + q].coerceAtLeast(0) * 22.5f - 90f }
        }
        first = false
        for (i in 0 until 5) { val a = s[Snap.ACT + i] / 1000f; act[i] += (a - act[i]) * (if (a > act[i]) 0.5f else 0.12f) }
        if (s[Snap.CHORD] != chordCode) { chordCode = s[Snap.CHORD]; chord = Native.chord(chordCode) }
        if (s[Snap.NEXT] != nextCode) { nextCode = s[Snap.NEXT]; nextChord = Native.chord(nextCode) }
        for (i in 0 until 8) { val k = if (s[Snap.SLOT + i] == 0) 0 else s[Snap.SLOT_CHORD + i]; if (k != codes[i]) { codes[i] = k; names[i] = if (k == 0) "-" else Native.chord(k) } }
        for (i in 0 until 3) if (s[Snap.LOG_SERIAL + i] != serial[i]) { serial[i] = s[Snap.LOG_SERIAL + i]; log[i] = Instrument.log(i); if (i == 0 && log[0].isNotEmpty()) freshAt = now }
        if (last != 0L && Instrument.playing) turn += (now - last) * 0.0004f
        last = now; invalidate()
    }

    @SuppressLint("DrawAllocation") override fun onDraw(g: Canvas) {
        val w = width.toFloat(); val h = height.toFloat(); val d = dp; val f = Theme.fill; val l = Theme.stroke; val now = SystemClock.uptimeMillis(); val t = now % 1000000 / 1000f
        // the field, turning about the disc
        val reach = hypot(w, h) * 0.62f; val ca = cos(turn); val sa = sin(turn)
        for (i in 0 until FIELD) { val x0 = (fx[i] - 0.5f) * 2 * reach; val y0 = (fy[i] - 0.5f) * 2 * reach; f.color = Theme.alpha(Theme.CREAM, fa[i] * (0.75f + 0.25f * sin(t * 1.3f + fp[i]))); g.drawCircle(cx + x0 * ca - y0 * sa, cy + x0 * sa + y0 * ca, fr[i] * d, f) }

        // the constellation
        val at = s[Snap.PROG_POS]; l.strokeWidth = d; l.color = Theme.FAINT; var before = -1
        for (i in 0 until 8) if (s[Snap.SLOT + i] != 0) { if (before >= 0) { val dx = px[i] - px[before]; val dy = py[i] - py[before]; val n = hypot(dx, dy).coerceAtLeast(1f); val e = 9 * d / n; g.drawLine(px[before] + dx * e, py[before] + dy * e, px[i] - dx * e, py[i] - dy * e, l) }; before = i }
        for (i in 0 until 8) {
            val st = s[Snap.SLOT + i]; val here = i == at && st != 0; val x = px[i]; val y = py[i]
            if (st == 0) { l.color = Theme.FAINT; g.drawCircle(x, y, 2.5f * d, l) }
            else if (here) { f.color = Theme.ACCENT; g.drawCircle(x, y, 5 * d, f); l.color = Theme.alpha(Theme.ACCENT, 0.75f); val r = (10 + 2 * sin(t * 3)) * d; g.drawLine(x - r, y, x + r, y, l); g.drawLine(x, y - r, x, y + r, l) }
            else { f.color = if (st == 2) Theme.CREAM else Theme.DIM; g.drawCircle(x, y, (if (st == 2) 4f else 3.2f) * d, f) }
            g.label(names[i], x, y - 17 * d, 12f * sp, if (here) Theme.CREAM else if (st == 0) Theme.FAINT else Theme.DIM, Theme.semibold, max = topW / 7 - 2 * d)
        }

        // the disc, its ring, the notes in orbit
        val held = s[Snap.HELD] != 0; l.color = Theme.CREAM; l.strokeWidth = (if (held) 3f else 1.6f) * d; f.color = Theme.GROUND; g.drawCircle(cx, cy, radius, f); g.drawCircle(cx, cy, radius, l)
        g.label(chord.ifEmpty { "-" }, cx, cy - (if (held) 6 * d else 0f), radius * 0.42f, Theme.CREAM, Theme.bold, max = radius * 1.7f); if (held) g.label("HOLD", cx, cy + radius * 0.42f, 11f * sp, Theme.ACCENT, Theme.bold)
        val ring = s[Snap.RING]; val r1 = radius * 1.2f
        if (ring >= 0) for (i in 0 until 32) { val a = (i / 32.0 * 2 * PI - PI / 2).toFloat(); val on = i < ring; f.color = if (!on) Theme.LINE else if (s[Snap.RING_LAST] != 0) Theme.ACCENT else Theme.CREAM; g.drawCircle(cx + r1 * cos(a), cy + r1 * sin(a), (if (on) 2.2f else 1.3f) * d, f) }
        for (m in motes) {
            val age = (now - m.born) / 1700f; if (m.born == 0L || age >= 1f) continue
            val r = radius * (if (m.orbit == 0) 1.4f else 1.58f) * (if (m.small) 1.04f else 1f); val a = Math.toRadians((m.angle + age * (if (m.orbit == 0) 70 else -50)).toDouble()); val b = (1 - age) * (1 - age)
            val x = cx + r * cos(a).toFloat(); val y = cy + r * sin(a).toFloat(); val q = (if (m.small) 1.7f else 3.6f) * d
            f.color = Theme.alpha(Theme.CREAM, b * 0.16f); g.drawCircle(x, y, q * 2.6f, f); f.color = Theme.alpha(Theme.CREAM, b * (if (m.small) 0.6f else 1f)); g.drawCircle(x, y, q, f)
        }

        // a planet a layer: how much it sounds, where its filter stands, whether it is heard
        for (i in 0 until 5) {
            val x = plx[i]; val y = ply[i]; val heard = s[Snap.HEARD + i] != 0; val ink = if (heard) Theme.CREAM else Theme.FAINT
            f.color = Theme.GROUND; g.drawCircle(x, y, plr, f); l.strokeWidth = 1.2f * d; l.color = if (heard) Theme.DIM else Theme.LINE; g.drawCircle(x, y, plr, l)
            f.color = ink; g.drawCircle(x, y, (plr * 0.72f * sqrt(act[i])).coerceAtLeast(if (heard) 1.5f * d else 0f), f)
            if (!heard) { l.color = Theme.FAINT; g.drawLine(x - plr * 0.6f, y + plr * 0.6f, x + plr * 0.6f, y - plr * 0.6f, l) }
            else { val a = (-PI / 2 + s[Snap.DRIFT + i] / 100.0 * 0.9).toFloat(); f.color = Theme.ACCENT; g.drawCircle(x + plr * cos(a), y + plr * sin(a), 2.2f * d, f) }
            val fl = s[Snap.FLASH + FLASHES[i]]; if (fl > 0) { l.color = Theme.alpha(Theme.ACCENT, (fl / 600f).coerceAtMost(1f)); l.strokeWidth = 2.5f * d; g.drawCircle(x, y, plr * 1.28f, l) }
            if (wide) g.label(LAYERS[i].uppercase(), x + plr + 9 * d, y, 12f * sp, if (heard) Theme.DIM else Theme.FAINT, Theme.semibold, Paint.Align.LEFT, w - x - plr - 10 * d) else g.label(LAYERS[i].uppercase(), x, y + plr + 11 * d, 10.5f * sp, if (heard) Theme.DIM else Theme.FAINT, Theme.semibold, max = plx[4] - plx[3] - 3 * d)
        }

        // the words
        val sec = SECTIONS.getOrElse(s[Snap.SECTION]) { "" }; val inBars = s[Snap.NEXT_IN]; val whenText = if (inBars == -2) "ON HOLD" else if (inBars < 0) "" else if (inBars <= 1) "ON THE BAR" else "IN $inBars BARS"
        val pr = s[Snap.PROG]; val prog = if (pr in 0..2) "ENDLESS · ${WALKS[pr]}" else if (pr >= 16) "LOOP ${(pr - 16) / 16 + 1}/${(pr - 16) % 16}" else ""
        val ev = if (s[Snap.EVOLVE] > 0) "EVOLVE ${s[Snap.EVOLVE]}%" else ""; val hi = if (now - freshAt < 2500) Theme.CREAM else Theme.DIM; val L = Paint.Align.LEFT; val R = Paint.Align.RIGHT
        if (wide) {
            val x = 8 * d; val cw = w * 0.24f; val u = min(h / 13.5f, 27 * d); var y = u * 0.8f
            fun head(t: String) { g.label(t, x, y, 11f * sp, Theme.DIM, Theme.semibold, L); l.color = Theme.LINE; l.strokeWidth = d; g.drawLine(x + 52 * d, y, cw, y, l); y += u }
            head("ARC"); g.label(sec, x, y, 20f * sp, Theme.CREAM, Theme.bold, L, cw); y += u * 1.25f
            head("PHRASE"); phrase(g, x + 5 * d, y - u * 0.1f, min(17 * d, cw / 9)); y += u * 0.8f; g.label(ev, x, y, 11f * sp, Theme.DIM, Theme.medium, L, cw); y += u * 0.95f
            head("NEXT"); g.label(nextChord, x, y, 20f * sp, Theme.CREAM, Theme.bold, L, cw); y += u; g.label(whenText, x, y, 12f * sp, Theme.CREAM, Theme.medium, L, cw); y += u * 0.75f; g.label(prog, x, y, 11f * sp, Theme.DIM, Theme.medium, L, cw); y += u * 1.1f
            head("LOG"); for (i in 0 until 3) { if (y < h - 4 * d) g.label(log[i], x, y, 12f * sp, if (i == 0) hi else Theme.FAINT, Theme.medium, L, cw); y += u * 0.72f }
        } else {
            val x = 12 * d; g.label("ARC", x, 10 * d, 10f * sp, Theme.DIM, Theme.semibold, L); g.label(sec, x, 27 * d, 18f * sp, Theme.CREAM, Theme.bold, L, w * 0.4f); phrase(g, x + 4 * d, 44 * d, 13 * d); g.label(ev, x + 116 * d, 44 * d, 10f * sp, Theme.DIM, Theme.medium, L)
            g.label("NEXT", w - x, 10 * d, 10f * sp, Theme.DIM, Theme.semibold, R); g.label(nextChord, w - x, 27 * d, 18f * sp, Theme.CREAM, Theme.bold, R, w * 0.4f); g.label(listOf(whenText, prog).filter { it.isNotEmpty() }.joinToString("  "), w - x, 44 * d, 10f * sp, Theme.DIM, Theme.medium, R, w * 0.5f)
            for (i in 0 until logN) g.label(log[i], x, logY + (i + 0.4f) * 15 * d, 11.5f * sp, if (i == 0) hi else Theme.FAINT, Theme.medium, L, w * 0.6f)
        }
    }
    private fun phrase(g: Canvas, x: Float, y: Float, gap: Float) {
        val d = dp; val p = s[Snap.PHRASE]
        for (i in 0 until 8) { val on = i == p && Instrument.playing; Theme.fill.color = if (on) Theme.CREAM else Theme.FAINT; g.drawCircle(x + i * gap, y, (if (on) 3.6f else 1.7f) * d, Theme.fill) }
    }

    companion object {
        private const val FIELD = 130
        val LAYERS = arrayOf("Drone", "Seq", "Lead", "Seq 2", "Atmos")
        private val MUTE = arrayOf("mute_drone", "mute_seq", "mute_lead", "mute_seq2", "mute_atmos"); private val SOLO = arrayOf("solo_drone", "solo_seq", "solo_lead", "solo_seq2", "solo_atmos")
        private val FLASHES = intArrayOf(0, 1, 2, 3, 5)                    // (the nudges' order: Drone, Seq, Lead, Seq 2, Space, Atmos)
        private val SECTIONS = arrayOf("EMERGE", "FLOW", "SOLO", "BRIDGE"); private val WALKS = arrayOf("HOME", "WANDER", "FREE")
    }
}
