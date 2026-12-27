// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet.ui

import android.content.Context
import android.view.View
import android.view.ViewGroup
import kotlin.math.ceil
import kotlin.math.min

/** Lays its children out by a rule given in code, in pixels: no scrolling, everything fits whatever the screen's shape. */
open class Board(c: Context, private val rule: (Board.(w: Int, h: Int) -> Unit)? = null) : ViewGroup(c) {
    init { clipChildren = false; importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_NO }
    override fun onMeasure(ws: Int, hs: Int) { setMeasuredDimension(MeasureSpec.getSize(ws), MeasureSpec.getSize(hs)) }
    override fun onLayout(ch: Boolean, l: Int, t: Int, r: Int, b: Int) { if (r > l && b > t) arrange(r - l, b - t) }
    protected open fun arrange(w: Int, h: Int) { rule?.invoke(this, w, h) }
    fun View.put(x: Int, y: Int, w: Int, h: Int) { val ww = w.coerceAtLeast(0); val hh = h.coerceAtLeast(0); measure(MeasureSpec.makeMeasureSpec(ww, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(hh, MeasureSpec.EXACTLY)); layout(x, y, x + ww, y + hh) }
    override fun shouldDelayChildPressedState() = false

    companion object {
        /** The columns that give n cells the most room, each about as wide as high. */
        fun columns(n: Int, w: Float, h: Float): Int {
            var best = 1; var score = 0f
            for (k in 1..n) { val rows = ceil(n / k.toFloat()); val s = min(w / k, h / rows * 1.05f) * (1f - 0.012f * (k * rows - n)); if (s > score * 1.001f) { score = s; best = k } }
            return best
        }
    }
}

/** Equal cells, as many columns as suit the room. */
class Grid(c: Context, cells: List<View>, private val fixed: Int = 0) : Board(c) {
    init { cells.forEach { addView(it) } }
    override fun arrange(w: Int, h: Int) {
        val n = childCount; if (n == 0) return
        val k = if (fixed > 0) fixed else columns(n, w.toFloat(), h.toFloat()); val rows = (n + k - 1) / k
        for (i in 0 until n) { val x = i % k; val y = i / k; getChildAt(i).put(w * x / k, h * y / rows, w * (x + 1) / k - w * x / k, h * (y + 1) / rows - h * y / rows) }
    }
}
