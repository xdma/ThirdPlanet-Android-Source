// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet.ui

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.os.Bundle
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import android.view.accessibility.AccessibilityNodeInfo
import app.thirdplanet.Control
import app.thirdplanet.Instrument
import kotlin.math.ceil
import kotlin.math.min
import kotlin.math.roundToInt

/** A button that is only words. */
@SuppressLint("ViewConstructor")
class TextButton(c: Context, private var words: String, private val size: Float = 14f, private val lit: () -> Boolean = { false }, private val choice: Boolean = false, act: () -> Unit) : View(c) {
    init { isFocusable = true; contentDescription = words; setOnClickListener { act(); performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK) } }
    fun words(s: String) { if (s != words) { words = s; contentDescription = s; invalidate() } }
    override fun onInitializeAccessibilityNodeInfo(i: AccessibilityNodeInfo) { super.onInitializeAccessibilityNodeInfo(i); i.className = "android.widget.Button"; if (choice) { i.isCheckable = true; i.isChecked = lit() } }
    override fun setPressed(p: Boolean) { super.setPressed(p); invalidate() }
    override fun onDraw(g: Canvas) {
        val d = dp; val on = lit(); Theme.fill.color = if (on) Theme.CREAM else if (isPressed) Theme.LINE else Theme.RAISED; val i = 3 * d; g.drawRoundRect(i, i, width - i, height - i, 8 * d, 8 * d, Theme.fill)
        if (isFocused && !isInTouchMode) { Theme.stroke.color = Theme.ACCENT; Theme.stroke.strokeWidth = 2 * d; g.drawRoundRect(i, i, width - i, height - i, 8 * d, 8 * d, Theme.stroke) }
        g.label(words, width / 2f, height / 2f, size * sp, if (on) Theme.GROUND else Theme.CREAM, Theme.semibold, max = width - 14 * d)
    }
}

/** Over everything: a control's list, or its value to the unit. A tap beside it or Back closes it. */
class Sheet(c: Context) : Board(c), Follows {
    private var control: Control? = null
    private var kids: List<View> = emptyList(); private var slider: Slider? = null; private var cols = 1; private var rows = 1
    private var px = 0; private var py = 0; private var pw = 0; private var ph = 0
    private var shown = Int.MIN_VALUE; private var text = ""; private var before: View? = null
    val isOpen get() = visibility == VISIBLE
    var onClosed: (() -> Unit)? = null

    init { visibility = GONE; setWillNotDraw(false); isClickable = true; importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_NO }

    fun open(q: Control) {
        before = rootView.findFocus(); control = q; shown = Int.MIN_VALUE; removeAllViews(); slider = null
        val quit = TextButton(context, "Close", 13f) { close() }
        kids = if (q.isChoice) (q.lo..q.hi).map { v -> TextButton(context, q.text(v), 15f, { Instrument.value(q) == v }, true) { Instrument.set(q, v); close() } } + quit
        else { val s = Slider(context, q); slider = s; listOf(s, TextButton(context, "−", 24f) { nudge(-1) }.also { it.contentDescription = "Less" }, TextButton(context, "+", 24f) { nudge(1) }.also { it.contentDescription = "More" }, TextButton(context, "Piece's own: ${q.text(Instrument.recipe(q))}", 13f) { Instrument.reset(q); follow() }, quit) }
        kids.forEach { addView(it) }; visibility = VISIBLE; follow(); requestLayout(); (if (q.isChoice) kids.getOrNull(Instrument.value(q) - q.lo) else slider)?.requestFocus()
    }
    fun close() { if (!isOpen) return; visibility = GONE; removeAllViews(); control = null; slider = null; before?.requestFocus(); before = null; onClosed?.invoke() }
    private fun nudge(d: Int) { control?.let { Instrument.set(it, Instrument.value(it) + d); follow() } }
    override fun follow() { val q = control ?: return; val v = Instrument.value(q); if (v != shown) { shown = v; text = q.text(v); invalidate(); kids.forEach { it.invalidate() } } }

    override fun arrange(w: Int, h: Int) {
        val q = control ?: return; val d = dp; val m = (12 * d).toInt(); val head = (54 * d).toInt()
        pw = min(w - 2 * m, (520 * d).toInt())
        if (q.isChoice) {
            val n = kids.size - 1; cols = if (n <= 4) 2 else if (w > 480 * d && n > 9) 4 else 3; rows = ceil(n / cols.toFloat()).toInt()
            val foot = (50 * d).toInt(); val ch = min((56 * d).toInt(), (h - 2 * m - head - foot - m) / rows); ph = head + rows * ch + foot + m / 2; spot(w, h, m); val iw = pw - 2 * m
            for (i in 0 until n) kids[i].put(px + m + iw * (i % cols) / cols, py + head + ch * (i / cols), iw / cols, ch)
            kids[n].put(px + pw - m - (110 * d).toInt(), py + ph - foot, (110 * d).toInt(), foot - m / 2)
        } else {
            val sh = min((64 * d).toInt(), h / 5); val b = (52 * d).toInt(); ph = head + (58 * d).toInt() + sh + b + 2 * m; if (ph > h - m) ph = h - m; spot(w, h, m)
            kids[0].put(px + m, py + ph - b - m - sh, pw - 2 * m, sh); val y = py + ph - b - m / 2; val iw = pw - 2 * m
            kids[1].put(px + m, y, iw / 6, b); kids[2].put(px + m + iw / 6, y, iw / 6, b); kids[3].put(px + m + iw / 3, y, iw * 5 / 12, b); kids[4].put(px + m + iw / 3 + iw * 5 / 12, y, iw - iw / 3 - iw * 5 / 12, b)
        }
    }
    private fun spot(w: Int, h: Int, m: Int) { px = (w - pw) / 2; py = if (h > w) h - ph - m else (h - ph) / 2 }

    override fun onDraw(g: Canvas) {
        val q = control ?: return; val d = dp; g.drawColor(0xB8000000.toInt()); val f = Theme.fill; f.color = Theme.PANEL; val l = px.toFloat(); val t = py.toFloat()
        g.drawRoundRect(l, t, l + pw, t + ph, 14 * d, 14 * d, f); Theme.stroke.color = Theme.LINE; Theme.stroke.strokeWidth = d; g.drawRoundRect(l, t, l + pw, t + ph, 14 * d, 14 * d, Theme.stroke)
        g.label(q.name, l + 20 * d, t + 29 * d, 17f * sp, Theme.CREAM, Theme.bold, android.graphics.Paint.Align.LEFT, pw - 40 * d)
        if (!q.isChoice) g.label(text, l + pw / 2f, t + (slider!!.top - py + 40 * d) / 2, 36f * sp, Theme.CREAM, Theme.bold, max = pw - 40 * d)
    }
    @SuppressLint("ClickableViewAccessibility") override fun onTouchEvent(e: MotionEvent): Boolean { if (e.actionMasked == MotionEvent.ACTION_UP && (e.x < px || e.x > px + pw || e.y < py || e.y > py + ph)) close(); return true }
}

/** The value over the sheet's whole width. */
@SuppressLint("ViewConstructor")
private class Slider(c: Context, private val q: Control) : View(c) {
    private var grabX = 0f; private var grabV = 0
    init { isFocusable = true }
    private fun x(v: Int) = 20 * dp + (width - 40 * dp) * (v - q.lo) / (q.hi - q.lo)
    @SuppressLint("ClickableViewAccessibility") override fun onTouchEvent(e: MotionEvent): Boolean {
        val per = (q.hi - q.lo) / (width - 40 * dp)
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> { val v = Instrument.value(q); if (kotlin.math.abs(e.x - x(v)) > 28 * dp) Instrument.set(q, (q.lo + (e.x - 20 * dp) * per).roundToInt()); grabX = e.x; grabV = Instrument.value(q) }
            MotionEvent.ACTION_MOVE -> { val v = (grabV + (e.x - grabX) * per).roundToInt().coerceIn(q.lo, q.hi); if (v != Instrument.value(q)) Instrument.set(q, v) }
        }
        invalidate(); return true
    }
    override fun onInitializeAccessibilityNodeInfo(i: AccessibilityNodeInfo) {
        super.onInitializeAccessibilityNodeInfo(i); val v = Instrument.value(q); i.className = "android.widget.SeekBar"; i.contentDescription = "${q.name}, ${q.text(v)}"
        i.rangeInfo = AccessibilityNodeInfo.RangeInfo.obtain(AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_INT, q.lo.toFloat(), q.hi.toFloat(), v.toFloat()); i.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_FORWARD); i.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_BACKWARD)
    }
    override fun performAccessibilityAction(a: Int, b: Bundle?): Boolean { val d = ((q.hi - q.lo) / 20).coerceAtLeast(1); return when (a) { AccessibilityNodeInfo.ACTION_SCROLL_FORWARD -> { Instrument.set(q, Instrument.value(q) + d); true }; AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD -> { Instrument.set(q, Instrument.value(q) - d); true }; else -> super.performAccessibilityAction(a, b) } }
    override fun onDraw(g: Canvas) {
        val d = dp; val y = height / 2f; val p = Theme.stroke; val v = Instrument.value(q); p.strokeWidth = 5 * d; p.color = Theme.LINE; g.drawLine(20 * d, y, width - 20 * d, y, p); p.color = Theme.CREAM
        g.drawLine(x(if (q.isBipolar) 0 else q.lo), y, x(v), y, p); Theme.fill.color = Theme.FAINT; g.drawCircle(x(Instrument.recipe(q)), y - 13 * d, 2.5f * d, Theme.fill); Theme.fill.color = Theme.CREAM; g.drawCircle(x(v), y, 12 * d, Theme.fill)
        if (isFocused && !isInTouchMode) { p.strokeWidth = 2 * d; p.color = Theme.ACCENT; g.drawCircle(x(v), y, 16 * d, p) }
    }
}
