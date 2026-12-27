// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet.ui

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.os.Bundle
import android.view.HapticFeedbackConstants
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration
import android.view.accessibility.AccessibilityNodeInfo
import android.view.accessibility.AccessibilityNodeInfo.AccessibilityAction
import app.thirdplanet.Control
import app.thirdplanet.Instrument
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

/** What follows the instrument's state: asked with every frame, draws itself anew only when something has changed. */
interface Follows { fun follow() }

/** A control on the screen. */
abstract class Cell(c: Context, val control: Control, val title: String) : View(c), Follows {
    protected var shown = Int.MIN_VALUE
    protected var text = ""
    /** What a screen reader says, where the title alone would not do ("Mute Drone" in the Drone's column). */
    var spoken = title
    /** Opens the control's list or its fine setting. */
    var onOpen: ((Control) -> Unit)? = null

    init { isFocusable = true; isClickable = true; defaultFocusHighlightEnabled = false; importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_YES }
    override fun follow() { val v = Instrument.value(control); if (v != shown) { shown = v; text = control.text(v); changed(); invalidate() } }
    protected open fun changed() {}
    protected fun outline(g: Canvas) { if (isFocused && !isInTouchMode) { val p = Theme.stroke; p.color = Theme.ACCENT; p.strokeWidth = 2 * dp; val i = 2 * dp; g.drawRoundRect(i, i, width - i, height - i, 8 * dp, 8 * dp, p) } }
    override fun onFocusChanged(on: Boolean, dir: Int, r: android.graphics.Rect?) { super.onFocusChanged(on, dir, r); invalidate() }
    override fun onInitializeAccessibilityNodeInfo(i: AccessibilityNodeInfo) { super.onInitializeAccessibilityNodeInfo(i); follow(); describe(i) }
    protected open fun describe(i: AccessibilityNodeInfo) { i.contentDescription = "$spoken, $text" }
}

/**
 * A value to turn: drag up or down (or sideways), tap for the exact setting or the list, double tap for the piece's own value.
 * A number is a dial; a choice shows its name and where it is in its list; `flat` is the star chart's strip, text alone.
 */
@SuppressLint("ViewConstructor")
class ValueCell(c: Context, control: Control, title: String = control.name, private val flat: Boolean = false) : Cell(c, control, title) {
    private val slop = ViewConfiguration.get(c).scaledTouchSlop
    private var downX = 0f; private var downY = 0f; private var from = 0; private var sent = 0; private var dragging = false; private var lastTap = 0L; private var pointer = -1
    private val tap = Runnable { onOpen?.invoke(control) }

    @SuppressLint("ClickableViewAccessibility") override fun onTouchEvent(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> { pointer = e.getPointerId(0); downX = e.x; downY = e.y; from = Instrument.value(control); sent = from; dragging = false; isPressed = true; invalidate() }
            MotionEvent.ACTION_MOVE -> {
                val i = e.findPointerIndex(pointer); if (i < 0) return true
                val dx = e.getX(i) - downX; val dy = e.getY(i) - downY
                if (!dragging && maxOf(abs(dx), abs(dy)) > slop) { dragging = true; removeCallbacks(tap); parent.requestDisallowInterceptTouchEvent(true); downX = e.getX(i); downY = e.getY(i); from = Instrument.value(control); sent = from; return true }
                if (dragging) {
                    val span = control.hi - control.lo; val way = if (control.isChoice) min(220f, 26f * span) else if (span > 130) 260f else 170f
                    val to = (from + (dx - dy) / dp * span / way).roundToInt().coerceIn(control.lo, control.hi)
                    if (to != sent) { sent = to; Instrument.set(control, to); if (control.isChoice || to == Instrument.recipe(control)) performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK); follow() }
                }
            }
            MotionEvent.ACTION_UP -> {
                isPressed = false; invalidate()
                if (!dragging) { if (e.eventTime - lastTap < DOUBLE) { removeCallbacks(tap); lastTap = 0; Instrument.reset(control); performHapticFeedback(HapticFeedbackConstants.LONG_PRESS); follow() } else { lastTap = e.eventTime; postDelayed(tap, DOUBLE) } }
                dragging = false
            }
            MotionEvent.ACTION_CANCEL -> { isPressed = false; dragging = false; invalidate() }
        }
        return true
    }
    override fun performClick(): Boolean { super.performClick(); onOpen?.invoke(control); return true }
    override fun onKeyDown(k: Int, e: KeyEvent): Boolean = when (k) {
        KeyEvent.KEYCODE_PLUS, KeyEvent.KEYCODE_NUMPAD_ADD, KeyEvent.KEYCODE_EQUALS -> { step(1); true }
        KeyEvent.KEYCODE_MINUS, KeyEvent.KEYCODE_NUMPAD_SUBTRACT -> { step(-1); true }
        else -> super.onKeyDown(k, e)
    }
    private fun step(d: Int) { Instrument.set(control, Instrument.value(control) + d); follow() }
    override fun describe(i: AccessibilityNodeInfo) {
        super.describe(i); i.className = "android.widget.SeekBar"
        i.rangeInfo = AccessibilityNodeInfo.RangeInfo.obtain(AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_INT, control.lo.toFloat(), control.hi.toFloat(), shown.toFloat())
        if (shown < control.hi) i.addAction(AccessibilityAction.ACTION_SCROLL_FORWARD); if (shown > control.lo) i.addAction(AccessibilityAction.ACTION_SCROLL_BACKWARD)
    }
    override fun performAccessibilityAction(a: Int, b: Bundle?): Boolean {
        val d = if (control.isChoice) 1 else ((control.hi - control.lo) / 20).coerceAtLeast(1)
        return when (a) { AccessibilityNodeInfo.ACTION_SCROLL_FORWARD -> { step(d); true }; AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD -> { step(-d); true }; else -> super.performAccessibilityAction(a, b) }
    }

    override fun onDraw(g: Canvas) {
        val w = width.toFloat(); val h = height.toFloat(); val d = dp; val hot = isPressed; val ink = if (hot) Theme.ACCENT else Theme.CREAM
        val at = if (control.hi > control.lo) (shown - control.lo).toFloat() / (control.hi - control.lo) else 0f
        if (flat) {
            val small = min(10.5f * sp, h * 0.3f)
            g.label(title.uppercase(), w / 2, h * 0.27f, small, Theme.DIM, Theme.medium, max = w - 6 * d)
            g.label(text, w / 2, h * 0.62f, min(15f * sp, h * 0.4f), ink, Theme.semibold, max = w - 6 * d)
            val y = h - 3 * d; val x0 = w * 0.2f; val x1 = w * 0.8f; val p = Theme.stroke; p.strokeWidth = 1.5f * d; p.color = Theme.LINE; g.drawLine(x0, y, x1, y, p)
            p.color = ink; val z = if (control.isBipolar) (0f - control.lo) / (control.hi - control.lo) else 0f; val a = x0 + (x1 - x0) * min(z, at); val b = x0 + (x1 - x0) * maxOf(z, at)
            if (control.isChoice) g.drawPoint(x0 + (x1 - x0) * at, y, p.also { it.strokeWidth = 4 * d }) else if (b - a > 0.5f) g.drawLine(a, y, b, y, p)
        } else if (control.isChoice) {
            val small = 11f * sp
            val r = min(h - 28 * d, 58 * d) / 2; val cy = (h - 20 * d) / 2; g.label(title, w / 2, min(h - 9 * d, cy + r + 13 * d), small, Theme.DIM, Theme.medium, max = w - 6 * d); val p = Theme.fill; p.color = if (hot) Theme.RAISED else Theme.PANEL
            g.drawRoundRect(5 * d, cy - r, w - 5 * d, cy + r, 7 * d, 7 * d, p)
            g.label(text, w / 2, cy - (if (r > 18 * d) 3 * d else 0f), 15f * sp, ink, Theme.semibold, max = w - 16 * d)
            val n = control.hi - control.lo + 1
            if (r > 18 * d) { val gap = min(6 * d, (w - 26 * d) / n); val x0 = w / 2 - gap * (n - 1) / 2; for (i in 0 until n) { p.color = if (i == shown - control.lo) Theme.ACCENT else Theme.FAINT; g.drawCircle(x0 + i * gap, cy + r - 8 * d, if (i == shown - control.lo) 2f * d else 1.2f * d, p) } }
        } else {
            val small = 11f * sp; val r = minOf((h - 22 * d) / 2 - 5 * d, w / 2 - 5 * d, 46 * d); val cx = w / 2; val cy = 3 * d + r + 3 * d + maxOf(0f, (h - 22 * d - 2 * r - 10 * d) / 2)
            g.label(title, cx, min(h - 9 * d, cy + r + 13 * d), small, Theme.DIM, Theme.medium, max = w - 4 * d)
            val p = Theme.stroke; p.strokeWidth = 3 * d; p.color = Theme.LINE; g.drawArc(cx - r, cy - r, cx + r, cy + r, 135f, 270f, false, p)
            val z = if (control.isBipolar) (0f - control.lo) / (control.hi - control.lo) else 0f
            p.color = ink; if (abs(at - z) > 0.001f) g.drawArc(cx - r, cy - r, cx + r, cy + r, 135f + 270f * min(at, z), 270f * abs(at - z), false, p)
            val a = Math.toRadians(135.0 + 270.0 * at); val q = Theme.fill; q.color = if (hot) Theme.ACCENT else Theme.CREAM; g.drawCircle(cx + r * cos(a).toFloat(), cy + r * sin(a).toFloat(), 3.6f * d, q)
            g.label(text, cx, cy, min(17f * sp, r * 0.72f), ink, Theme.semibold, max = 2 * r - 10 * d)
        }
        outline(g)
    }
    private companion object { const val DOUBLE = 260L }
}

/** Two states: a tap turns it over. Lit while on. */
@SuppressLint("ViewConstructor")
class SwitchCell(c: Context, control: Control, title: String = control.name, private val hot: Boolean = false, private val onText: String = "ON", private val offText: String = "OFF") : Cell(c, control, title) {
    init { setOnClickListener { Instrument.toggle(control); performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK); follow() } }
    override fun describe(i: AccessibilityNodeInfo) { i.contentDescription = spoken; i.className = "android.widget.Switch"; i.isCheckable = true; i.isChecked = shown != 0; i.text = if (shown != 0) "On" else "Off" }
    override fun setPressed(p: Boolean) { super.setPressed(p); invalidate() }
    override fun onDraw(g: Canvas) {
        val d = dp; val on = shown != 0; val r = box(g, if (on) (if (hot) Theme.ACCENT else Theme.CREAM) else if (isPressed) Theme.RAISED else Theme.PANEL, if (on) 0 else Theme.LINE)
        val ink = if (on) Theme.GROUND else Theme.CREAM
        if (r > 21 * d && (if (on) onText else offText).isNotBlank()) { g.label(title, width / 2f, height / 2f - 7 * d, 13.5f * sp, ink, Theme.semibold, max = width - 14 * d); g.label(if (on) onText else offText, width / 2f, height / 2f + 11 * d, 10f * sp, if (on) Theme.alpha(Theme.GROUND, 0.75f) else Theme.DIM, Theme.semibold, max = width - 14 * d) }
        else g.label(title, width / 2f, height / 2f, 13f * sp, ink, Theme.semibold, max = width - 12 * d)
        outline(g)
    }
}

/** Acts once. */
@SuppressLint("ViewConstructor")
class ActionCell(c: Context, control: Control, title: String = control.name, private val note: String = "", private val act: () -> Unit = { Instrument.set(control, 1) }) : Cell(c, control, title) {
    private var lit = 0f
    init { setOnClickListener { act(); lit = 1f; performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK); postInvalidateOnAnimation() } }
    override fun follow() {}
    override fun describe(i: AccessibilityNodeInfo) { i.contentDescription = spoken; i.className = "android.widget.Button" }
    override fun setPressed(p: Boolean) { super.setPressed(p); invalidate() }
    override fun onDraw(g: Canvas) {
        val d = dp; val r = box(g, if (isPressed) Theme.RAISED else Theme.GROUND, Theme.FAINT)
        if (lit > 0f) { box(g, Theme.alpha(Theme.ACCENT, lit), 0); lit -= 0.06f; postInvalidateOnAnimation() }
        val two = r > 21 * d && note.isNotEmpty(); g.label(title, width / 2f, height / 2f - (if (two) 7 * d else 0f), 13.5f * sp, Theme.CREAM, Theme.semibold, max = width - 14 * d)
        if (two) g.label(note, width / 2f, height / 2f + 11 * d, 10f * sp, Theme.DIM, Theme.medium, max = width - 12 * d)
        outline(g)
    }
}

/** The cell's button: a rounded box in the middle, no higher than a finger needs. Returns half its height. */
private fun View.box(g: Canvas, color: Int, line: Int): Float {
    val d = dp; val r = min(height - 8 * d, 62 * d) / 2; val cy = height / 2f; Theme.fill.color = color
    g.drawRoundRect(4 * d, cy - r, width - 4 * d, cy + r, 8 * d, 8 * d, Theme.fill)
    if (line != 0) { val p = Theme.stroke; p.color = line; p.strokeWidth = d; g.drawRoundRect(4.5f * d, cy - r + d / 2, width - 4.5f * d, cy + r - d / 2, 8 * d, 8 * d, p) }
    return r
}

/** A step of the pattern (or its accent): lit when set, ringed as it plays. */
@SuppressLint("ViewConstructor")
class StepCell(c: Context, control: Control, private val step: Int, private val accent: Boolean, private val at: () -> Int, private val length: () -> Int) : Cell(c, control, control.name) {
    private var now = false; private var out = false
    init { setOnClickListener { Instrument.toggle(control); performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK); follow() } }
    override fun follow() { super.follow(); val n = !accent && at() == step; val o = step >= length(); if (n != now || o != out) { now = n; out = o; invalidate() } }
    override fun describe(i: AccessibilityNodeInfo) { i.contentDescription = spoken; i.className = "android.widget.Switch"; i.isCheckable = true; i.isChecked = shown != 0; i.text = if (shown != 0) "On" else "Off" }
    override fun onDraw(g: Canvas) {
        val d = dp; val on = shown != 0; val i = 3 * d; val p = Theme.fill; val a = if (out) 0.35f else 1f
        if (accent) { p.color = if (on) Theme.alpha(Theme.ACCENT, a) else Theme.PANEL; g.drawRoundRect(i, i, width - i, height - i, 5 * d, 5 * d, p); g.label("ACC", width / 2f, height / 2f, min(10f * sp, height * 0.5f), if (on) Theme.GROUND else Theme.FAINT, Theme.semibold, max = width - 8 * d) }
        else {
            p.color = if (on) Theme.alpha(Theme.CREAM, a) else if (step % 4 == 0) Theme.RAISED else Theme.PANEL; g.drawRoundRect(i, i, width - i, height - i, 6 * d, 6 * d, p)
            g.label("${step + 1}", width / 2f, height / 2f, 14f * sp, if (on) Theme.GROUND else Theme.alpha(Theme.DIM, a), Theme.semibold)
            if (now) { val s = Theme.stroke; s.color = Theme.ACCENT; s.strokeWidth = 2.5f * d; g.drawRoundRect(i, i, width - i, height - i, 6 * d, 6 * d, s) }
        }
        outline(g)
    }
}

/** A line of text that is worked out with every frame. */
@SuppressLint("ViewConstructor")
class LineView(c: Context, private val size: Float, private val color: Int, private val align: Paint.Align = Paint.Align.LEFT, private val words: () -> String) : View(c), Follows {
    private var s = ""
    override fun follow() { val n = words(); if (n != s) { s = n; contentDescription = n; invalidate() } }
    override fun onDraw(g: Canvas) { val x = when (align) { Paint.Align.LEFT -> 4 * dp; Paint.Align.RIGHT -> width - 4 * dp; else -> width / 2f }; g.label(s, x, height / 2f, size * sp, color, Theme.medium, align, width - 8 * dp) }
}
