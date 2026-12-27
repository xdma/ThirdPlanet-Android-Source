// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Typeface
import android.view.View
import app.thirdplanet.R

/** Black, cream, one red: the look of Third Planet's star chart, by Dima Shostak. */
object Theme {
    const val GROUND = 0xFF050505.toInt(); const val PANEL = 0xFF12110F.toInt(); const val RAISED = 0xFF1C1A17.toInt(); const val LINE = 0xFF35322C.toInt()
    const val CREAM = 0xFFEFE6D2.toInt(); const val DIM = 0xFF968E7E.toInt(); const val FAINT = 0xFF5A554B.toInt(); const val ACCENT = 0xFFE2553F.toInt()
    lateinit var medium: Typeface; lateinit var semibold: Typeface; lateinit var bold: Typeface
    private var loaded = false
    fun load(c: Context) { if (loaded) return; loaded = true; medium = c.resources.getFont(R.font.barlow_medium); semibold = c.resources.getFont(R.font.barlow_semibold); bold = c.resources.getFont(R.font.barlow_bold) }

    // Shared by everything that draws: the main thread's alone, set before each use.
    val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeCap = Paint.Cap.ROUND }
    val type = Paint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG)

    fun alpha(color: Int, a: Float) = (color and 0xFFFFFF) or ((a.coerceIn(0f, 1f) * (color ushr 24)).toInt() shl 24)
}

val View.dp: Float get() = resources.displayMetrics.density
/** Text size: follows the system's font size, but no further than the cells can hold. */
val View.sp: Float get() = resources.displayMetrics.density * resources.configuration.fontScale.coerceIn(0.85f, 1.2f)

/** One line, its middle at y, no wider than `max`: it shrinks to 60 %, then it is cut. */
fun Canvas.label(s: String, x: Float, y: Float, size: Float, color: Int, face: Typeface = Theme.medium, align: Paint.Align = Paint.Align.CENTER, max: Float = Float.MAX_VALUE) {
    if (s.isEmpty()) return
    val p = Theme.type; p.typeface = face; p.textSize = size; p.color = color; p.textAlign = align
    var t = s; val w = p.measureText(t)
    if (w > max) { p.textSize = size * (max / w).coerceAtLeast(0.6f); if (p.measureText(t) > max * 1.01f) { val n = p.breakText(t, true, max - p.measureText("…"), null); t = t.substring(0, n.coerceAtLeast(1)) + "…" } }
    drawText(t, x, y - (p.ascent() + p.descent()) / 2, p)
}
