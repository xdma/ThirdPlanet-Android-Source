// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet

/** One of the instrument's controls, as native/third-planet/src/params.h lists them. */
class Control(val index: Int, val id: String, val name: String, val kind: String, val lo: Int, val hi: Int, val def: Int, val isSwitch: Boolean, val isChoice: Boolean) {
    val isAction get() = kind == "action"
    val isBipolar get() = lo < 0 && hi > 0 && !isChoice
    fun text(v: Int): String = Native.text(index, v)
}

/** Where things lie in the picture of the state (native/host/host.h, enum Snap). */
object Snap {
    const val PAD = 256; const val CHORD = 257; const val NEXT = 258; const val NEXT_IN = 259; const val SECTION = 260; const val PHRASE = 261
    const val EVOLVE = 262; const val PROG = 263; const val RING = 264; const val RING_LAST = 265; const val PLAYING = 266; const val HELD = 267
    const val LOCKED = 268; const val EXTERNAL = 269; const val SOLO = 270; const val CLOCK = 271; const val CLOCK_BPM = 272
    const val STEP0 = 273; const val STEP1 = 274; const val HITS0 = 275; const val HITS1 = 276; const val REPS0 = 277; const val REPS1 = 278
    const val DENSITY = 279; const val DENSITY_WAY = 280; const val LOAD = 281; const val PROG_POS = 282; const val EXPORT = 283; const val BOOTS = 284
    const val SLOT = 288; const val SLOT_CHORD = 296; const val ACT = 304; const val HEARD = 309; const val DRIFT = 314; const val DRIFT_WAY = 319
    const val FLASH = 324; const val LOG_SERIAL = 330; const val LOG = 336; const val SIZE = 360
}

/** The instrument as the screen sees it: its controls, and the picture of its state, taken anew each frame. Main thread only. */
object Instrument {
    val controls: List<Control> by lazy {
        val t = Native.controls()
        List(t.size / 6) { i ->
            val r = t[6 * i + 3].split(' ').map { it.toInt() }
            Control(i, t[6 * i], t[6 * i + 1], t[6 * i + 2], r[0], r[1], r[2], 's' in t[6 * i + 4], 'c' in t[6 * i + 4])
        }
    }
    private val byId by lazy { controls.associateBy { it.id } }
    val snap by lazy { check(Native.pictureSize() == Snap.SIZE) { "the picture has another size" }; IntArray(Snap.SIZE) }

    // A value set by hand is shown at once: the engine has it a block later, and the picture a frame after that.
    private val hand by lazy { IntArray(controls.size) }
    private val until by lazy { LongArray(controls.size) }
    private const val SETTLE_MS = 150L

    /** Counts what a hand has changed, for the autosave. */
    var touches = 0; private set
    private var releaseAgain = false

    fun control(id: String): Control = byId[id] ?: error("no control $id")
    fun poll() { Native.picture(snap); if (releaseAgain) releaseAgain = !Native.releasePads() }
    fun value(c: Control): Int = if (until[c.index] > now()) hand[c.index] else snap[c.index]
    fun value(id: String): Int = value(control(id))
    fun isOn(id: String): Boolean = value(id) != 0

    fun set(c: Control, v: Int) {
        val to = v.coerceIn(c.lo, c.hi)
        if (Native.set(c.index, to) && !c.isAction) { hand[c.index] = to; until[c.index] = now() + SETTLE_MS }
        touches++
    }
    fun set(id: String, v: Int) = set(control(id), v)
    fun toggle(c: Control) = set(c, if (value(c) != 0) 0 else 1)
    fun act(id: String) = set(control(id), 1)
    /** Back to what the piece has it at. */
    fun reset(c: Control) = set(c, recipe(c))
    fun recipe(c: Control): Int = Native.recipe(c.index, value("piece"))

    fun pad(k: Int, down: Boolean) { if (!Native.pad(k, down) && !down) releaseAgain = true }      // (a full queue: rather let everything go than leave a note hanging)
    fun releasePads() { if (!Native.releasePads()) releaseAgain = true }

    val playing get() = snap[Snap.PLAYING] != 0
    val following get() = value("sync") != 0

    /** The log's line, UTF-8 in eight ints. */
    fun log(line: Int): String {
        val b = ByteArray(32); var n = 0
        for (i in 0 until 8) { val v = snap[Snap.LOG + 8 * line + i]; for (k in 0 until 4) b[n++] = (v ushr (8 * k)).toByte() }
        return String(b, 0, b.indexOf(0.toByte()).let { if (it < 0) 32 else it }, Charsets.UTF_8)
    }
    private fun now() = android.os.SystemClock.uptimeMillis()
}
