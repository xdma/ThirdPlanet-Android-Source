// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet

/** libthirdplanet.so: the instrument (native/android/jni.cpp says what each call does). */
object Native {
    init { System.loadLibrary("thirdplanet") }

    // the instrument
    @JvmStatic external fun controls(): Array<String>
    @JvmStatic external fun text(i: Int, v: Int): String
    @JvmStatic external fun recipe(i: Int, piece: Int): Int
    @JvmStatic external fun leadNote(pad: Int, root: Int, mode: Int): Int
    @JvmStatic external fun padName(k: Int): String
    @JvmStatic external fun chord(code: Int): String
    @JvmStatic external fun set(i: Int, v: Int): Boolean
    @JvmStatic external fun pad(k: Int, down: Boolean): Boolean
    @JvmStatic external fun releasePads(): Boolean
    @JvmStatic external fun pictureSize(): Int
    @JvmStatic external fun picture(to: IntArray)

    // its state
    /** null: there is no state yet that could be saved (just after a start or a load); again in a moment. */
    @JvmStatic external fun session(): ByteArray?
    @JvmStatic external fun load(data: ByteArray?, play: Int): Int
    @JvmStatic external fun write(path: String, data: ByteArray, backup: Boolean): Boolean
    @JvmStatic external fun progression(): Array<String>?

    // MIDI
    @JvmStatic external fun midiIn(d: ByteArray, off: Int, n: Int, ns: Long, src: Int)
    @JvmStatic external fun midiGone()
    @JvmStatic external fun midiPoll(data: ByteArray, ts: LongArray): Int
    @JvmStatic external fun midiOptions(clockOut: Boolean, inMs: Int, outMs: Int)
    @JvmStatic external fun midiSinks(any: Boolean)

    // sound
    @JvmStatic external fun audioDefaults(rate: Int, burst: Int)
    @JvmStatic external fun audio(on: Boolean): Boolean
    @JvmStatic external fun idle(on: Boolean)
    @JvmStatic external fun bursts(n: Int)
    @JvmStatic external fun audioNumbers(): IntArray
    @JvmStatic external fun audioAlive(): Boolean
    @JvmStatic external fun audioApi(): String

    // direct USB
    @JvmStatic external fun usbPlan(fd: Int, raw: ByteArray): IntArray?
    @JvmStatic external fun usbSetup(plan: IntArray): IntArray?
    @JvmStatic external fun usbStart(plan: IntArray): Boolean
    @JvmStatic external fun usbStop()
    @JvmStatic external fun usbReset(fd: Int): Boolean
    @JvmStatic external fun usbDepth(ms: Int)
    @JvmStatic external fun usbError(): String
    @JvmStatic external fun usbMidiPort(fd: Int, raw: ByteArray): IntArray?
    @JvmStatic external fun usbMidiIn(d: ByteArray, n: Int, ns: Long, src: Int)
    @JvmStatic external fun usbMidiPack(cable: Int, d: ByteArray, off: Int, n: Int, out: ByteArray, at: Int): Int
}
