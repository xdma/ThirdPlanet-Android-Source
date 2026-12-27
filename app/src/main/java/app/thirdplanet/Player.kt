// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet

import android.annotation.SuppressLint
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.util.Log

/**
 * When the instrument sounds, and what Android has a say in: other apps' sound, headphones pulled out, the app in the
 * background. While the app is seen the sound is on, playing or not (the Lead's pads, the tails); away from the screen it
 * stays on as long as the piece plays or follows a clock, with a notification. Main thread only.
 */
object Player {
    private const val TAG = "thirdplanet"
    private lateinit var app: Context
    private lateinit var am: AudioManager
    private val main = Handler(Looper.getMainLooper())
    private var ready = false

    var visible = false; private set
    /** Another app has taken the sound for a moment (a call): it comes back by itself. */
    var paused = false; private set
    var sounding = false; private set
    private var focused = false
    private var service = false
    private var usbAway = false                          // a USB interface is lent back to Android while nothing sounds

    fun start(c: Context) {
        if (ready) return
        ready = true; app = c.applicationContext; am = app.getSystemService(AudioManager::class.java)
        Native.audioDefaults(am.getProperty(AudioManager.PROPERTY_OUTPUT_SAMPLE_RATE)?.toIntOrNull() ?: 0, am.getProperty(AudioManager.PROPERTY_OUTPUT_FRAMES_PER_BUFFER)?.toIntOrNull() ?: 0)
        Native.bursts(Prefs.bursts); Native.usbDepth(Prefs.usbDepth); Native.midiOptions(Prefs.clockOut, Prefs.clockIn, Prefs.clockOutMs)
        val f = IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY)
        if (Build.VERSION.SDK_INT >= 33) app.registerReceiver(noisy, f, Context.RECEIVER_NOT_EXPORTED) else @SuppressLint("UnspecifiedRegisterReceiverFlag") app.registerReceiver(noisy, f)
    }

    fun shown() { visible = true; off = false; main.removeCallbacks(away); update() }
    fun hidden() { visible = false; update(); look() }

    /** Looks after the piece while nobody looks at it: the frame loop does not run then. It goes on through a call, until sound and notification are both gone. */
    private val away = object : Runnable {
        override fun run() { if (visible) return; Instrument.poll(); update(); Store.tick(); if (sounding || service) look() else { Store.save(); Store.flush() } }
    }
    private fun look() { if (!visible) { main.removeCallbacks(away); main.postDelayed(away, 500) } }

    // What a hand (or a rule here) has just asked for counts before the picture shows it: after rest() the piece does not play.
    private val plays get() = Instrument.isOn("play")
    private val wanted get() = Prefs.background && !off && (plays || Instrument.following)
    private var off = false                              // stopped from the notification: quiet until the app is seen again, whatever a leader's clock does
    private var idle = false
    private var startAsked = 0L
    private var lostAt = 0L

    /** Called with every frame: brings sound, focus and notification in line with what the instrument does. */
    fun update() {
        val heard = visible || wanted
        if (plays && heard && !focused && !paused) { if (!focus()) { rest(); Log.i(TAG, "no sound now: another app has it") } }
        // (not while another app has the sound for a moment: with the request goes the word that it is over)
        if (focused && !paused && (!heard || !plays && !Instrument.following)) { focused = false; am.abandonAudioFocusRequest(request) }
        val now = android.os.SystemClock.uptimeMillis()
        // The native side finds another way out by itself when one goes, for five seconds; after that it has to be asked.
        if (!sounding || Native.audioAlive()) lostAt = 0 else if (lostAt == 0L) lostAt = now else if (now - lostAt > 1500) { lostAt = 0; sounding = false; Log.i(TAG, "the sound is gone") }
        val s = wanted && (visible || service)
        if (s != service) { service = if (s) PlaybackService.start(app) else { PlaybackService.stop(); false } }
        val i = visible || service
        if (i != idle) { idle = i; Native.idle(i) }
        val on = !paused && heard
        if (on != sounding && (!on || now - startAsked > 1000)) {       // (an output that does not open is asked for again, not in every frame)
            startAsked = now; sounding = if (on) Native.audio(true) else { Native.audio(false); false }
        }
        val a = !visible && !sounding
        if (a != usbAway) { usbAway = a; if (a) Usb.away() else Usb.back() }
    }

    fun play(on: Boolean) { Instrument.set("play", if (on) 1 else 0) }
    private fun rest() = play(false)
    /** The hand wants the sound back that another app has taken. */
    fun takeBack() { if (paused && focus()) { paused = false; update() } }

    /** From the notification: the piece rests, and with nobody looking the sound goes too (half a second later, when it has heard it). */
    fun stopped() {
        rest(); off = !visible
        if (paused && !visible) { paused = false; focused = false; am.abandonAudioFocusRequest(request) }
        look()
    }
    fun serviceGone() { service = false }

    private fun focus(): Boolean { focused = am.requestAudioFocus(request) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED; return focused }
    private val request by lazy {
        AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
            .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
            .setOnAudioFocusChangeListener({ c ->
                Log.i(TAG, "audio focus: $c")
                when (c) {
                    AudioManager.AUDIOFOCUS_LOSS -> { focused = false; paused = false; rest() }
                    AudioManager.AUDIOFOCUS_LOSS_TRANSIENT -> { paused = true }
                    AudioManager.AUDIOFOCUS_GAIN -> { paused = false }
                }
                update(); look()
            }, main).build()
    }
    private val noisy = object : BroadcastReceiver() { override fun onReceive(c: Context?, i: Intent?) { if (!Usb.ownsSound()) { Log.i(TAG, "headphones out: the piece rests"); rest(); look() } } }
}
