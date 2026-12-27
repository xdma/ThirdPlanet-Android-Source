// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet.ui

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Rect
import android.os.Build
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import android.view.accessibility.AccessibilityNodeInfo
import app.thirdplanet.Instrument
import app.thirdplanet.Native
import app.thirdplanet.Player
import app.thirdplanet.Prefs
import kotlin.math.min

/**
 * The three pad banks: the Lead's degrees, the effects, the moves. A pad acts while a finger is on it; a finger that slides goes
 * on to the next pad without a gap, which the Lead plays legato. With LATCH on, a tap holds a pad until it is tapped again.
 */
class PadsView(c: Context) : Board(c), Follows {
    private inner class Pad(c: Context, val slot: Int) : View(c) {
        var down = false; var flash = 0f
        init { isFocusable = true; isClickable = true; importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_YES; setOnClickListener { if (latch) toggle(id0()) else { press(id0(), true); postDelayed({ press(it0, false) }, 400) } } }
        private var it0 = 0
        private fun id0(): Int { it0 = first() + slot; return it0 }
        override fun onInitializeAccessibilityNodeInfo(i: AccessibilityNodeInfo) { super.onInitializeAccessibilityNodeInfo(i); i.className = "android.widget.Button"; i.contentDescription = name(first() + slot); i.isCheckable = true; i.isChecked = down || first() + slot in latched }
        override fun onDraw(g: Canvas) {
            val d = dp; val k = first() + slot; val on = down || k in latched; val i = 3 * d; val p = Theme.fill
            val root = bank == 0 && slot % perOctave == 0
            p.color = if (on) Theme.ACCENT else if (root) Theme.RAISED else Theme.PANEL
            g.drawRoundRect(i, i, width - i, height - i, 9 * d, 9 * d, p)
            val s = Theme.stroke; s.strokeWidth = d; s.color = if (on) Theme.ACCENT else if (root) Theme.FAINT else Theme.LINE; g.drawRoundRect(i, i, width - i, height - i, 9 * d, 9 * d, s)
            if (flash > 0f && !on) { s.color = Theme.alpha(Theme.CREAM, flash); s.strokeWidth = 2 * d; g.drawRoundRect(i, i, width - i, height - i, 9 * d, 9 * d, s) }
            val ink = if (on) Theme.GROUND else Theme.CREAM
            if (bank == 0) {
                g.label(note(slot), width / 2f, height / 2f - 2 * d, min(19f * sp, height * 0.36f), ink, Theme.bold)
                g.label("${slot + 1}", 11 * d, 14 * d, 10f * sp, if (on) Theme.GROUND else Theme.DIM, Theme.medium)
            } else g.label(names[k], width / 2f, height / 2f, min(14f * sp, height * 0.3f), ink, Theme.semibold, max = width - 14 * d)
            if (isFocused && !isInTouchMode) { s.color = Theme.CREAM; s.strokeWidth = 2 * d; g.drawRoundRect(i, i, width - i, height - i, 9 * d, 9 * d, s) }
        }
    }
    private inner class Tab(c: Context, val text: String, val on: () -> Boolean, val hot: Boolean, act: () -> Unit) : View(c) {
        init { isFocusable = true; contentDescription = text; setOnClickListener { act(); performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK) } }
        override fun onInitializeAccessibilityNodeInfo(i: AccessibilityNodeInfo) { super.onInitializeAccessibilityNodeInfo(i); i.isCheckable = true; i.isChecked = on() }
        override fun onDraw(g: Canvas) {
            val d = dp; val lit = on(); if (lit) { Theme.fill.color = if (hot) Theme.ACCENT else Theme.CREAM; g.drawRoundRect(3 * d, 5 * d, width - 3 * d, height - 5 * d, 6 * d, 6 * d, Theme.fill) }
            else if (hot || isFocused && !isInTouchMode) { Theme.stroke.color = if (hot) Theme.FAINT else Theme.ACCENT; Theme.stroke.strokeWidth = d; g.drawRoundRect(3 * d, 5 * d, width - 3 * d, height - 5 * d, 6 * d, 6 * d, Theme.stroke) }
            g.label(text, width / 2f, height / 2f, 12.5f * sp, if (lit) Theme.GROUND else Theme.DIM, Theme.semibold, max = width - 12 * d)
        }
    }

    private val names = List(40) { Native.padName(it) }
    private var bank = Prefs.bank.coerceIn(0, 2)
    private var latch = false
    private val latched = HashSet<Int>()                         // pads held without a finger, in any bank
    private val fingers = HashMap<Int, Int>()                    // finger -> pad (its number in the instrument), -1 beside the pads
    private val pads = List(16) { Pad(c, it) }
    private val tabs = listOf(Tab(c, "LEAD", { bank == 0 }, false) { show(0) }, Tab(c, "FX", { bank == 1 }, false) { show(1) }, Tab(c, "MOVES", { bank == 2 }, false) { show(2) },
        Tab(c, "LATCH", { latch }, true) { latch = !latch; if (!latch) unlatch(); redraw() })
    private var root = -1; private var mode = -1; private var perOctave = 7; private var lastPad = 0; private var lastBoot = 0
    private val area = Rect()

    init { (tabs + pads).forEach { addView(it) } }

    private fun first() = when (bank) { 0 -> 0; 1 -> 16; else -> 32 }
    private fun count() = if (bank == 2) 8 else 16
    private fun name(k: Int) = if (k < 16) "Lead ${k + 1}, ${note(k)}" else names[k]
    private fun note(k: Int) = NOTES[Native.leadNote(k, root.coerceAtLeast(0), mode.coerceAtLeast(0)) % 12]
    private fun show(b: Int) { letGo(); bank = b; Prefs.bank = b; pads.forEachIndexed { i, p -> p.visibility = if (i < count()) VISIBLE else GONE }; requestLayout(); redraw() }
    private fun redraw() { tabs.forEach { it.invalidate() }; pads.forEach { it.invalidate() } }

    override fun arrange(w: Int, h: Int) {
        val head = (36 * dp).toInt(); val tw = w / 4
        tabs.forEachIndexed { i, t -> t.put(i * tw, 0, if (i == 3) w - 3 * tw else tw, head) }
        val n = count(); val cols = if (n == 8 && w > (h - head) * 1.6f) 4 else if (n == 8) (if (w > h - head) 4 else 2) else if (w > (h - head) * 2.6f) 8 else 4; val rows = n / cols; area.set(0, head, w, h)
        for (i in 0 until 16) { val p = pads[i]; if (i >= n) { p.visibility = GONE; continue }; val x = i % cols; val y = rows - 1 - i / cols       // (pad 1 at the bottom left, as on the MPC)
            p.put(w * x / cols, head + (h - head) * y / rows, w * (x + 1) / cols - w * x / cols, (h - head) * (y + 1) / rows - (h - head) * y / rows) }
        if (Build.VERSION.SDK_INT >= 29) systemGestureExclusionRects = listOf(Rect(0, maxOf(head, h - (200 * dp).toInt()), w, h))
    }

    override fun follow() {
        val r = Instrument.value("root"); val m = Instrument.value("mode")
        if (r != root || m != mode) { root = r; mode = m; perOctave = (1..12).first { Native.leadNote(it, r, m) - r >= 12 }; pads.forEach { it.invalidate() } }
        val boots = Instrument.snap[app.thirdplanet.Snap.BOOTS]
        if (boots != lastBoot) { lastBoot = boots; if (latched.isNotEmpty()) { latched.clear(); redraw() } }          // (another session: it has let go of everything)
        val p = Instrument.snap[app.thirdplanet.Snap.PAD]
        if (p != lastPad) { lastPad = p; val k = p - 200 - first(); if (k in 0 until count()) { pads[k].flash = 1f; pads[k].invalidate() } }
        for (q in pads) if (q.flash > 0f) { q.flash = (q.flash - 0.04f).coerceAtLeast(0f); q.invalidate() }
    }

    // ---- fingers: this view takes them all, the pads only draw (and answer a screen reader) ----
    override fun onInterceptTouchEvent(e: MotionEvent) = area.contains(e.x.toInt(), e.y.toInt())
    @SuppressLint("ClickableViewAccessibility") override fun onTouchEvent(e: MotionEvent): Boolean {
        val i = e.actionIndex
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                if (e.actionMasked == MotionEvent.ACTION_DOWN) { requestUnbufferedDispatch(e); parent.requestDisallowInterceptTouchEvent(true) }
                Player.takeBack(); val k = at(e.getX(i), e.getY(i))
                if (latch && k >= 0) { toggle(k); return true }
                fingers[e.getPointerId(i)] = k; if (k >= 0) press(k, true)
            }
            MotionEvent.ACTION_MOVE -> for (n in 0 until e.pointerCount) { val id = e.getPointerId(n); val was = fingers[id] ?: continue; val k = at(e.getX(n), e.getY(n)); if (k != was && k >= 0) { fingers[id] = k; press(k, true); if (was >= 0) press(was, false) } }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> fingers.remove(e.getPointerId(i))?.let { if (it >= 0) press(it, false) }
            MotionEvent.ACTION_CANCEL -> letGo()
        }
        return true
    }
    private fun at(x: Float, y: Float): Int { for (p in pads) if (p.visibility == VISIBLE && x >= p.left && x < p.right && y >= p.top && y < p.bottom) return first() + p.slot; return -1 }
    private fun press(k: Int, down: Boolean) {
        Instrument.pad(k, down); val s = k - first()
        if (s in 0 until count()) { pads[s].down = if (down) true else fingers.values.any { it == k }; pads[s].invalidate() }
    }
    private fun toggle(k: Int) { if (latched.remove(k)) Instrument.pad(k, false) else { latched.add(k); Instrument.pad(k, true) }; performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK); val s = k - first(); if (s in 0 until count()) pads[s].invalidate() }
    private fun unlatch() { latched.forEach { Instrument.pad(it, false) }; latched.clear() }
    /** Every finger lifted, as far as the instrument knows. */
    fun letGo() { fingers.values.forEach { if (it >= 0) Instrument.pad(it, false) }; fingers.clear(); pads.forEach { it.down = false; it.invalidate() } }
    /** The app is being left: nothing stays held but what plays by itself. */
    fun release() { letGo(); latched.clear(); latch = false; Instrument.releasePads(); redraw() }

    companion object { val NOTES = arrayOf("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B") }
}
