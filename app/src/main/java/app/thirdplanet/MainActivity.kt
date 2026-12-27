// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet

import android.Manifest
import android.annotation.SuppressLint
import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.content.pm.PackageManager
import android.content.res.Configuration
import android.graphics.Canvas
import android.graphics.Path
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.text.InputType
import android.util.Log
import android.view.Choreographer
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.Toast
import android.window.OnBackInvokedCallback
import android.window.OnBackInvokedDispatcher
import app.thirdplanet.ui.Board
import app.thirdplanet.ui.Follows
import app.thirdplanet.ui.PadsView
import app.thirdplanet.ui.Pages
import app.thirdplanet.ui.Sheet
import app.thirdplanet.ui.SwitchCell
import app.thirdplanet.ui.SystemPage
import app.thirdplanet.ui.TextButton
import app.thirdplanet.ui.Theme
import app.thirdplanet.ui.ValueCell
import app.thirdplanet.ui.dp
import app.thirdplanet.ui.label
import app.thirdplanet.ui.sp
import kotlin.concurrent.thread
import kotlin.math.min

/** The one screen: a bar on top, the page, the pads beside or below it, the pages' names at the bottom. */
class MainActivity : Activity(), SystemPage.Host {
    private lateinit var root: Board; private lateinit var top: Board; private lateinit var nav: Nav; private lateinit var holder: FrameLayout; private lateinit var pads: PadsView; private lateinit var sheet: Sheet; private lateinit var banner: Banner
    private lateinit var pages: Pages; private val made = HashMap<Int, View>(); private var page = 0
    private val following = ArrayList<Follows>()
    private var running = false; private var exports = -1; private var pending: Pair<String, ByteArray>? = null; private var awake = false
    private var back: Any? = null

    // ---- its life ----
    override fun onCreate(b: Bundle?) {
        super.onCreate(b)
        Theme.load(this); Player.start(this); Store.start(this); Midi.start(this); Usb.start(this)
        pages = Pages(this, { sheet.open(it); backOn() }, { show(it) }, { exports = -2; Instrument.act("export_chords") })
        build(); show(Prefs.page.coerceIn(0, Pages.NAMES.size - 1))
        Store.notice?.let { say(it, true); Store.notice = null }
    }
    override fun onStart() { super.onStart(); running = true; Player.shown(); Choreographer.getInstance().postFrameCallback(frame) }
    override fun onPause() { super.onPause(); pads.letGo(); Store.save() }
    override fun onStop() { super.onStop(); running = false; pads.release(); Instrument.poll(); Player.hidden(); Store.save(); Store.flush() }
    override fun onConfigurationChanged(n: Configuration) {
        super.onConfigurationChanged(n); bars(); made.remove(Pages.SYSTEM); if (page == Pages.SYSTEM) show(page)   // (its texts and rows are made for one width)
        fun all(v: View) { v.requestLayout(); v.invalidate(); if (v is ViewGroup) for (i in 0 until v.childCount) all(v.getChildAt(i)) }; all(root)
    }

    private val frame = object : Choreographer.FrameCallback {
        override fun doFrame(ns: Long) {
            if (!running) return
            Instrument.poll(); Player.update(); Store.tick()
            for (f in following) f.follow()
            (made[page] as? ViewGroup)?.let { follow(it) }
            if (sheet.isOpen) sheet.follow()
            watch(); Choreographer.getInstance().postFrameCallback(this)
        }
    }
    private fun follow(v: View) { if (v is Follows) v.follow(); if (v is ViewGroup && v !is SystemPage) for (i in 0 until v.childCount) follow(v.getChildAt(i)) }
    private fun watch() {
        val on = Prefs.keepAwake && Instrument.playing
        if (on != awake) { awake = on; if (on) window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) else window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) }
        val e = Instrument.snap[Snap.EXPORT]
        if (exports == -1) exports = e else if (exports == -2 || e != exports) Native.progression()?.let { exports = e; create("${it[0]}.progression", it[1].toByteArray()) }
        if (Instrument.playing && Prefs.background && !Prefs.askedNotifications && Build.VERSION.SDK_INT >= 33) {
            Prefs.askedNotifications = true
            if (checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS), 1)
        }
    }

    // ---- the screen ----
    private fun build() {
        val play = PlayButton(); val piece = PieceView(); val tempo = ValueCell(this, Instrument.control("tempo"), "BPM", true).also { it.onOpen = { c -> sheet.open(c); backOn() } }; val clock = ClockView()
        val hold = SwitchCell(this, Instrument.control("hold"), "HOLD", true, "", ""); val lock = SwitchCell(this, Instrument.control("lock"), "LOCK", false, "", "")
        val grid = TextButton(this, "PADS", 13f, { Prefs.pads && page != Pages.SYSTEM }, true) { Prefs.pads = !Prefs.pads; if (!Prefs.pads) pads.release(); root.requestLayout() }
        following += listOf(play, piece, tempo, clock, hold, lock)
        top = Board(this) { w, h ->
            val d = resources.displayMetrics.density; val b = min(58 * d, w / 7f).toInt(); val p = min(h, (56 * d).toInt()); val t = (if (w > 560 * d) 90 * d else 62 * d).toInt()
            play.put(0, 0, p, h); val x = w - 3 * b; hold.put(x, 0, b, h); lock.put(x + b, 0, b, h); grid.put(x + 2 * b, (4 * d).toInt(), b, h - (8 * d).toInt()); tempo.put(x - t, 0, t, h - (3 * d).toInt()); clock.put(x - t, 0, t, h); piece.put(p, 0, x - t - p, h)
        }.also { v -> listOf(play, piece, tempo, clock, hold, lock, grid).forEach { v.addView(it) } }
        nav = Nav(); holder = FrameLayout(this); pads = PadsView(this); sheet = Sheet(this); banner = Banner(); following += pads; following += banner
        root = Board(this) { fw, fh ->
            val d = resources.displayMetrics.density; val l = paddingLeft; val t = paddingTop; val w = fw - l - paddingRight; val h = fh - t - paddingBottom; val low = h < 480 * d
            val th = ((if (low) 44 else 54) * d).toInt(); val rows = if (w < (if (low) 500 else 620) * d) 2 else 1; nav.rows = rows; val nh = (rows * (if (low) 38 else if (rows == 2) 38 else 46) * d).toInt(); val mh = h - th - nh
            this@MainActivity.top.put(l, t, w, th); nav.put(l, t + h - nh, w, nh); val withPads = Prefs.pads && page != Pages.SYSTEM; pads.visibility = if (withPads) View.VISIBLE else View.GONE
            if (!withPads) holder.put(l, t + th, w, mh)
            else if (w > h) { val pw = min(w * 0.42f, min(mh * 1.05f, 560 * d)).toInt(); holder.put(l, t + th, w - pw, mh); val ph = min(mh, (pw * 1.15f).toInt()); pads.put(l + w - pw, t + th + mh - ph, pw, ph) }
            else { val ph = min(mh * 0.42f, 36 * d + 4 * 96 * d).toInt(); holder.put(l, t + th, w, mh - ph); pads.put(l, t + th + mh - ph, w, ph) }
            banner.put(l, t + th, w, (40 * d).toInt()); sheet.setPadding(l, t, paddingRight, paddingBottom); sheet.put(0, 0, fw, fh)
        }.also { r -> r.setBackgroundColor(Theme.GROUND); listOf(top, holder, pads, nav, banner, sheet).forEach { r.addView(it) } }
        setContentView(root); bars()
        root.setOnApplyWindowInsetsListener { v, i ->
            if (Build.VERSION.SDK_INT >= 30) { val s = i.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout()); v.setPadding(s.left, s.top, s.right, s.bottom); WindowInsets.CONSUMED }
            else { @Suppress("DEPRECATION") v.setPadding(i.systemWindowInsetLeft, i.systemWindowInsetTop, i.systemWindowInsetRight, i.systemWindowInsetBottom); @Suppress("DEPRECATION") i.consumeSystemWindowInsets() }
        }
    }
    /** A phone on its side has no height to give away: the status bar goes. */
    private fun bars() {
        val q = resources.configuration; val hide = q.orientation == Configuration.ORIENTATION_LANDSCAPE && q.smallestScreenWidthDp < 600
        if (Build.VERSION.SDK_INT >= 30) window.insetsController?.let { it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE; if (hide) it.hide(WindowInsets.Type.statusBars()) else it.show(WindowInsets.Type.statusBars()) }
        else @Suppress("DEPRECATION") { window.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_LAYOUT_STABLE or if (hide) View.SYSTEM_UI_FLAG_FULLSCREEN or View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY else 0 }
    }
    private fun show(n: Int) {
        page = n; Prefs.page = n
        val v = made.getOrPut(n) { if (n == Pages.SYSTEM) SystemPage(this, this) else pages.make(n) }
        holder.removeAllViews(); holder.addView(v); nav.invalidateAll(); top.getChildAt(top.childCount - 1).invalidate(); root.requestLayout()
        if (v is SystemPage) v.sessionsChanged()
    }

    /** The pages' names, in one row or two. */
    private inner class Nav : Board(this@MainActivity) {
        private inner class Tab(val i: Int) : View(context) {
            init { isFocusable = true; setOnClickListener { show(i) } }
            override fun onInitializeAccessibilityNodeInfo(n: android.view.accessibility.AccessibilityNodeInfo) { super.onInitializeAccessibilityNodeInfo(n); n.className = "android.widget.Button"; n.contentDescription = "${Pages.NAMES[i]} page"; n.isSelected = page == i }
            override fun onDraw(g: Canvas) {
                val d = dp; val on = page == i; Theme.fill.color = if (on) Theme.ACCENT else Theme.LINE; g.drawRoundRect(4 * d, 2 * d, width - 4 * d, (if (on) 5 else 3) * d, d, d, Theme.fill)
                g.label(Pages.NAMES[i], width / 2f, height / 2f + 2 * d, 12.5f * sp, if (on) Theme.CREAM else Theme.DIM, if (on) Theme.bold else Theme.semibold, max = width - 6 * d)
                if (isFocused && !isInTouchMode) { Theme.stroke.color = Theme.ACCENT; Theme.stroke.strokeWidth = 2 * d; g.drawRoundRect(2 * d, 6 * d, width - 2 * d, height - 2 * d, 6 * d, 6 * d, Theme.stroke) }
            }
        }
        var rows = 2
        init { for (i in Pages.NAMES.indices) addView(Tab(i)) }
        fun invalidateAll() { for (i in 0 until childCount) getChildAt(i).invalidate() }
        override fun arrange(w: Int, h: Int) { val r = rows; val k = childCount / r; for (i in 0 until childCount) { val x = i % k; getChildAt(i).put(w * x / k, h * (i / k) / r, w * (x + 1) / k - w * x / k, h / r) } }
    }
    private inner class PlayButton : View(this@MainActivity), Follows {
        private var on = false; private val tri = Path()
        init { isFocusable = true; setOnClickListener { Player.takeBack(); Instrument.toggle(Instrument.control("play")); performHapticFeedback(android.view.HapticFeedbackConstants.CLOCK_TICK); follow() } }
        override fun follow() { val n = Instrument.isOn("play"); if (n != on) { on = n; contentDescription = null; invalidate() } }
        override fun onInitializeAccessibilityNodeInfo(i: android.view.accessibility.AccessibilityNodeInfo) { super.onInitializeAccessibilityNodeInfo(i); i.className = "android.widget.ToggleButton"; i.contentDescription = "Play"; i.isCheckable = true; i.isChecked = on }
        override fun onDraw(g: Canvas) {
            val d = dp; val r = min(width, height) / 2f - 5 * d; val x = width / 2f; val y = height / 2f; Theme.fill.color = if (on) Theme.ACCENT else Theme.CREAM; g.drawCircle(x, y, r, Theme.fill); Theme.fill.color = Theme.GROUND; val q = r * 0.36f
            if (on) g.drawRoundRect(x - q, y - q, x + q, y + q, 2 * d, 2 * d, Theme.fill) else { tri.rewind(); tri.moveTo(x - q * 0.8f, y - q * 1.25f); tri.lineTo(x + q * 1.35f, y); tri.lineTo(x - q * 0.8f, y + q * 1.25f); tri.close(); g.drawPath(tri, Theme.fill) }
            if (isFocused && !isInTouchMode) { Theme.stroke.color = Theme.CREAM; Theme.stroke.strokeWidth = 2 * d; g.drawCircle(x, y, r + 3 * d, Theme.stroke) }
        }
    }
    /** The piece, its key, the chord; a lamp each for MIDI in and out. A tap lists the pieces. */
    private inner class PieceView : View(this@MainActivity), Follows {
        private val q = Instrument.control("piece"); private val root = Instrument.control("root"); private val mode = Instrument.control("mode"); private var a = ""; private var b = ""; private var key = -1; private var inn = false; private var out = false
        init { isFocusable = true; setOnClickListener { sheet.open(q); backOn() } }
        override fun follow() {
            val k = Instrument.value(q) + 100 * Instrument.value(root) + 10000 * Instrument.value(mode) + 1000000 * (if (page == 0) 0 else Instrument.snap[Snap.CHORD] % 2000); val now = System.nanoTime(); val i = now - Midi.lastIn < 150_000_000L; val o = now - Midi.lastOut < 150_000_000L
            if (k != key) { key = k; a = q.text(Instrument.value(q)); b = "${root.text(Instrument.value(root))} ${mode.text(Instrument.value(mode))}" + if (page == 0) "" else "  ·  ${Native.chord(Instrument.snap[Snap.CHORD])}"; contentDescription = "Piece $a, $b"; invalidate() }
            if (i != inn || o != out) { inn = i; out = o; invalidate() }
        }
        override fun onDraw(g: Canvas) {
            val d = dp; val left = android.graphics.Paint.Align.LEFT; g.label(a, 6 * d, height * 0.34f, 17f * sp, Theme.CREAM, Theme.bold, left, width - 22 * d); g.label(b, 6 * d, height * 0.72f, 12f * sp, Theme.DIM, Theme.medium, left, width - 22 * d)
            if (inn) { Theme.fill.color = Theme.ACCENT; g.drawCircle(width - 9 * d, height * 0.34f, 2.6f * d, Theme.fill) }; if (out) { Theme.fill.color = Theme.CREAM; g.drawCircle(width - 9 * d, height * 0.72f, 2.6f * d, Theme.fill) }
            if (isFocused && !isInTouchMode) { Theme.stroke.color = Theme.ACCENT; Theme.stroke.strokeWidth = 2 * d; g.drawRoundRect(d, d, width - d, height - d, 6 * d, 6 * d, Theme.stroke) }
        }
    }
    /** In the tempo's place while Sync is on: the leader's tempo, and how things stand with it. */
    private inner class ClockView : View(this@MainActivity), Follows {
        private var on = false; private var key = -1; private var a = ""; private var b = ""
        init { visibility = GONE; isFocusable = true; setBackgroundColor(Theme.GROUND); setOnClickListener { show(Pages.SYSTEM) } }
        override fun follow() {
            val n = Instrument.isOn("sync"); if (n != on) { on = n; visibility = if (n) VISIBLE else GONE }
            val s = Instrument.snap[Snap.CLOCK]; val k = s * 100000 + Instrument.snap[Snap.CLOCK_BPM]; if (n && k != key) { key = k; a = arrayOf("EXT", "WAITING", "READY", "NEXT BAR", "EXT", "LOST")[s.coerceIn(0, 5)]; b = if (s < 2) "–" else "%.1f".format(Instrument.snap[Snap.CLOCK_BPM] / 100f); contentDescription = "External clock, $a, $b"; invalidate() }
        }
        override fun onDraw(g: Canvas) { g.label(a, width / 2f, height * 0.27f, 10.5f * sp, Theme.ACCENT, Theme.semibold, max = width - 4 * dp); g.label(b, width / 2f, height * 0.62f, 15f * sp, Theme.CREAM, Theme.semibold, max = width - 6 * dp) }
    }
    /** Says why there is no sound, and takes it back. */
    private inner class Banner : View(this@MainActivity), Follows {
        private var s = ""
        init { visibility = GONE; setOnClickListener { Player.takeBack() } }
        override fun follow() { val n = if (Player.paused) "Another app has the sound. Tap to take it back." else if (!Player.sounding) "The phone gives no sound output. Trying again…" else ""; if (n != s) { s = n; contentDescription = n; visibility = if (n.isEmpty()) GONE else VISIBLE; invalidate() } }
        override fun onDraw(g: Canvas) { val i = 4 * dp; Theme.fill.color = Theme.ACCENT; g.drawRoundRect(i, i, width - i, height - i, 8 * dp, 8 * dp, Theme.fill); g.label(s, width / 2f, height / 2f, 14f * sp, Theme.GROUND, Theme.semibold, max = width - 24 * dp) }
    }

    // ---- keys and Back ----
    override fun dispatchKeyEvent(e: KeyEvent): Boolean {
        if (e.action == KeyEvent.ACTION_DOWN && e.repeatCount == 0) when (e.keyCode) { KeyEvent.KEYCODE_SPACE, KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE, KeyEvent.KEYCODE_HEADSETHOOK -> { Player.takeBack(); Instrument.toggle(Instrument.control("play")); return true }; KeyEvent.KEYCODE_ESCAPE -> if (sheet.isOpen) { sheet.close(); return true } }
        return super.dispatchKeyEvent(e)
    }
    @SuppressLint("NewApi") private fun backOn() {
        if (Build.VERSION.SDK_INT < 33 || back != null) return
        val b = OnBackInvokedCallback { sheet.close() }; back = b; onBackInvokedDispatcher.registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, b)
        sheet.onClosed = { (back as? OnBackInvokedCallback)?.let { onBackInvokedDispatcher.unregisterOnBackInvokedCallback(it) }; back = null }
    }
    @Deprecated("before Android 13") @SuppressLint("GestureBackNavigation") override fun onBackPressed() { if (sheet.isOpen) sheet.close() else @Suppress("DEPRECATION") super.onBackPressed() }

    // ---- sessions and files ----
    private fun say(s: String, long: Boolean = false) = Toast.makeText(this, s, if (long) Toast.LENGTH_LONG else Toast.LENGTH_SHORT).show()
    private fun ask(title: String, yes: String, act: () -> Unit) { AlertDialog.Builder(this).setTitle(title).setPositiveButton(yes) { _, _ -> act() }.setNegativeButton("Cancel", null).show() }
    private fun relist() { (made[Pages.SYSTEM] as? SystemPage)?.sessionsChanged() }
    override fun saveAs() {
        val e = EditText(this).apply { inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_CAP_SENTENCES; setSingleLine(); setText(Instrument.control("piece").let { it.text(Instrument.value(it)) }); selectAll(); hint = "Name" }
        val f = FrameLayout(this).apply { val p = (20 * root.dp).toInt(); setPadding(p, p / 2, p, 0); addView(e) }
        AlertDialog.Builder(this).setTitle("Save the session as").setView(f).setPositiveButton("Save") { _, _ ->
            val n = Store.clean(e.text.toString()); val go = { if (Store.saveAs(n)) say("Saved: $n") else say("It could not be saved", true); relist() }
            if (n.isEmpty()) say("It needs a name") else if (Store.exists(n)) ask("“$n” is there already. Replace it?", "Replace") { go() } else go()
        }.setNegativeButton("Cancel", null).show(); e.requestFocus()
    }
    override fun openSession(name: String) = ask("Open “$name”? What plays now is replaced.", "Open") { say(if (Store.open(name)) "Opened: $name" else "“$name” cannot be read. Nothing has changed.", !Store.exists(name)) }
    override fun delete(name: String) = ask("Delete “$name”?", "Delete") { if (!Store.delete(name)) say("It could not be deleted", true); relist() }
    override fun fresh() = ask("Start afresh? All ten pieces go back to how they came. Saved sessions stay.", "Start afresh") { Store.fresh() }
    override fun export(name: String?) { val b = if (name == null) Native.session() else Store.bytes(name); if (b == null) say(if (name == null) "Not ready yet. Please try again." else "“$name” cannot be read", true) else create("${name ?: ("Third Planet " + Instrument.control("piece").let { it.text(Instrument.value(it)) })}.tpa", b) }
    override fun import() { runCatching { @Suppress("DEPRECATION") startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), IMPORT) }.onFailure { say("This phone has no file picker", true) } }
    private fun create(name: String, data: ByteArray) {
        pending = name to data
        runCatching { @Suppress("DEPRECATION") startActivityForResult(Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/octet-stream").putExtra(Intent.EXTRA_TITLE, name), CREATE) }.onFailure { say("This phone has no file picker", true) }
    }
    @Deprecated("the platform's own way without AndroidX") override fun onActivityResult(q: Int, result: Int, i: Intent?) {
        val uri: Uri = i?.data ?: return; if (result != RESULT_OK) return
        when (q) {
            CREATE -> { val (name, data) = pending ?: return say("Android has closed the app meanwhile. Please export again.", true); pending = null
                thread { val ok = runCatching { contentResolver.openOutputStream(uri, "wt")!!.use { it.write(data) } }.onFailure { Log.w("thirdplanet", "export", it) }.isSuccess; runOnUiThread { say(if (ok) "Exported: $name" else "The file could not be written", !ok) } } }
            IMPORT -> thread { val b = runCatching { contentResolver.openInputStream(uri)!!.use { s -> val a = ByteArray(Store.MAX.toInt() + 1); var n = 0; while (n < a.size) { val k = s.read(a, n, a.size - n); if (k < 0) break; n += k }; a.copyOf(n) } }.getOrNull()
                runOnUiThread { say(if (b != null && Store.take(b)) "Session imported" else "This is not a Third Planet session. Nothing has changed.", true) } }
        }
    }
    override fun licences() {
        val names = assets.list("licenses")?.sorted() ?: emptyList()
        AlertDialog.Builder(this).setTitle("Licences and authors").setItems(names.map { it.removeSuffix(".txt") }.toTypedArray()) { _, i ->
            read(names[i].removeSuffix(".txt"), "licenses/" + names[i])
        }.setPositiveButton("Close", null).show()
    }
    override fun privacy() = read("Privacy policy", "privacy.txt")
    override fun source() { runCatching { startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(BuildConfig.SOURCE))) }.onFailure { say("This phone has no browser. The source is at ${BuildConfig.SOURCE}", true) } }
    private fun read(title: String, file: String) { AlertDialog.Builder(this).setTitle(title).setMessage(assets.open(file).bufferedReader().readText()).setPositiveButton("Close", null).show() }
    private companion object { const val CREATE = 11; const val IMPORT = 12 }
}
