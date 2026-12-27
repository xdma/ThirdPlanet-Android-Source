// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
package app.thirdplanet

import android.annotation.SuppressLint
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbInterface
import android.hardware.usb.UsbManager
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

/**
 * Direct USB audio: takes an audio interface away from Android and lets the native driver play on it. A device is taken only
 * after the user has chosen it; the choice is remembered by vendor, product and name. Everything here runs on one thread.
 */
object Usb {
    private const val TAG = "thirdplanet"; private const val PERMISSION = "app.thirdplanet.USB_PERMISSION"; private const val WATCH_MS = 500L
    private class Claim(val dev: UsbDevice, val conn: UsbDeviceConnection, val ifaces: List<UsbInterface>, var plan: IntArray) { var midi: DirectMidi? = null }

    private val h by lazy { Handler(HandlerThread("tp-usb").apply { start() }.looper) }
    private var ctx: Context? = null
    private var um: UsbManager? = null
    @Volatile private var claim: Claim? = null
    private var asking: String? = null                                  // node of the device whose permission dialog is open
    private val failed = HashMap<String, String>()                      // key -> message
    private var parked: String? = null                                  // node of the device that was given back because the app was left
    private var noAutoUntil = 0L                                        // our own reset looks like a device that was just plugged in
    @Volatile private var quietUntil = 0L
    /** What the screen lists. state: idle, asking, running, failed (why: message). */
    data class Entry(val id: Int, val name: String, val state: String, val message: String, val format: String)
    @Volatile var devices: List<Entry> = emptyList(); private set
    @Volatile private var started = false
    var onChange: (() -> Unit)? = null

    private val receiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context?, i: Intent?) {
            @Suppress("DEPRECATION") val d = i?.getParcelableExtra<UsbDevice>(UsbManager.EXTRA_DEVICE)
            when (i?.action) {
                // Android's own drivers need a moment, they are in the way when both start at the same time.
                UsbManager.ACTION_USB_DEVICE_ATTACHED -> { if (d != null) { if (SystemClock.uptimeMillis() > noAutoUntil) failed.remove(key(d)); h.postDelayed({ auto(d.deviceName) }, 500) }; update() }
                UsbManager.ACTION_USB_DEVICE_DETACHED -> {
                    if (d != null && asking == d.deviceName) asking = null
                    val c2 = claim; if (d != null && parked == d.deviceName) parked = null
                    if (c2 != null && d != null && c2.dev.deviceName == d.deviceName) { Log.i(TAG, "usb: ${name(d)} was unplugged"); quiet(); handBack(c2, false) }; update()
                }
                PERMISSION -> { val node = asking ?: return; asking = null; val dev = find { it.deviceName == node }; if (dev != null) { if (um?.hasPermission(dev) == true) take(dev) else fail(dev, "Access was not allowed") }; update() }
            }
        }
    }

    /** Safe to call again. Does nothing on a phone without USB host support. */
    @SuppressLint("UnspecifiedRegisterReceiverFlag", "WrongConstant") @Synchronized fun start(c: Context) {
        if (started || !c.packageManager.hasSystemFeature(PackageManager.FEATURE_USB_HOST)) return
        started = true; val a = c.applicationContext
        h.post {
            ctx = a; um = a.getSystemService(Context.USB_SERVICE) as? UsbManager
            val f = IntentFilter(PERMISSION).apply { addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED); addAction(UsbManager.ACTION_USB_DEVICE_DETACHED) }
            if (Build.VERSION.SDK_INT >= 33) a.registerReceiver(receiver, f, null, h, Context.RECEIVER_NOT_EXPORTED) else a.registerReceiver(receiver, f, null, h)
            update(); list().forEach { auto(it.deviceName) }
        }
    }
    /** Gives the device back before the process may end: Android cannot use it until it was reset. */
    @Synchronized fun stop() {
        if (!started) return
        started = false; val done = CountDownLatch(1)
        h.post { runCatching { ctx?.unregisterReceiver(receiver) }; h.removeCallbacksAndMessages(null); claim?.let { handBack(it, true) }; asking = null; done.countDown() }
        done.await(2, TimeUnit.SECONDS)
    }
    fun connect(id: Int) { h.post { val d = find { it.deviceId == id } ?: return@post update(); prefs().edit().putBoolean(key(d), true).apply(); failed.remove(key(d)); connect(d); update() } }
    /** Forgets the choice too, also that of a device that did not work or that Android is still asking about. */
    fun disconnect(id: Int) { h.post {
        val c = claim; val d = if (c != null && c.dev.deviceId == id) c.dev else find { it.deviceId == id }; if (ctx == null || d == null) return@post update()
        prefs().edit().remove(key(d)).apply(); failed.remove(key(d)); if (asking == d.deviceName) asking = null
        if (c != null && c.dev.deviceName == d.deviceName) handBack(c, true); update()
    } }
    /**
     * The app has left the screen and nothing plays: other apps may want the device, and Android could end the process without a
     * chance to give it back. Soon enough for Android to still let us run, late enough for a short look at another app.
     */
    private val park = Runnable { claim?.let { Log.i(TAG, "usb: given back while the app is away"); parked = it.dev.deviceName; handBack(it, true); update() } }
    fun away() { if (started) { h.removeCallbacks(park); h.postDelayed(park, 5000) } }
    fun back() { if (started) h.post { 
        h.removeCallbacks(park); val n = parked; parked = null; if (n != null) noAutoUntil = 0
        if (claim == null) { val d = find { it.deviceName == n }; if (d != null) connect(d) else list().forEach { auto(it.deviceName) } }          // also one that was plugged in meanwhile
        update()
    } }
    /** True while our own taking and giving back makes Android report a lost output. */
    fun ownsSound() = claim != null || SystemClock.uptimeMillis() < quietUntil
    /** As with headphones that are pulled out: the phone must not go on aloud. */
    private fun quiet() { Handler(Looper.getMainLooper()).post { Player.play(false) } }

    // ---- devices ----
    private fun prefs() = ctx!!.getSharedPreferences("usb", Context.MODE_PRIVATE)
    private fun name(d: UsbDevice): String = d.productName?.trim()?.takeIf { it.isNotEmpty() } ?: "USB audio"
    private fun key(d: UsbDevice) = "%04x:%04x:%s".format(d.vendorId, d.productId, name(d))
    private fun streams(d: UsbDevice) = (0 until d.interfaceCount).map { d.getInterface(it) }.filter { it.interfaceClass == UsbConstants.USB_CLASS_AUDIO && it.interfaceSubclass == 2 }
    private fun plays(i: UsbInterface) = (0 until i.endpointCount).any { val e = i.getEndpoint(it); e.type == UsbConstants.USB_ENDPOINT_XFER_ISOC && e.direction == UsbConstants.USB_DIR_OUT }
    private fun list(): List<UsbDevice> = runCatching { um?.deviceList?.values?.filter { d -> streams(d).any { plays(it) } } }.getOrNull() ?: emptyList()
    private fun find(f: (UsbDevice) -> Boolean) = list().firstOrNull(f)
    private fun update() {
        val c = claim
        devices = list().map { d ->
            val mine = c != null && c.dev.deviceName == d.deviceName; val msg = failed[key(d)]; val p = if (mine) c!!.plan else null
            Entry(d.deviceId, name(d), if (mine) "running" else if (asking == d.deviceName) "asking" else if (msg != null) "failed" else "idle", if (mine) "" else msg ?: "",
                if (p != null) "${p[22]} Hz, ${p[15]} bit, ${p[13]} out" else "")
        }
        Handler(Looper.getMainLooper()).post { onChange?.invoke() }
    }
    private fun fail(d: UsbDevice, why: String) { Log.w(TAG, "usb: ${name(d)}: $why"); failed[key(d)] = why; noAutoUntil = SystemClock.uptimeMillis() + 5000 }

    // ---- taking and giving back ----
    /** A remembered device came back. Android forgets the permission when the cable is pulled, so it may have to ask again. */
    private fun auto(node: String) {
        val d = find { it.deviceName == node } ?: return
        if (claim != null || asking != null || SystemClock.uptimeMillis() < noAutoUntil || failed.containsKey(key(d)) || !prefs().getBoolean(key(d), false)) return
        if (um?.hasPermission(d) == true || Player.visible) connect(d); update()
    }
    private fun connect(d: UsbDevice) {
        claim?.let { if (it.dev.deviceName == d.deviceName) return; handBack(it, true) }
        val m = um ?: return; if (m.hasPermission(d)) { take(d); return }
        // Android writes the answer into the intent, so it must be mutable; it is addressed to this package only.
        val pi = PendingIntent.getBroadcast(ctx, 0, Intent(PERMISSION).setPackage(ctx!!.packageName), PendingIntent.FLAG_UPDATE_CURRENT or (if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0))
        asking = d.deviceName; runCatching { m.requestPermission(d, pi) }.onFailure { asking = null; fail(d, "Android refused to ask for access") }
    }
    private fun take(d: UsbDevice) {
        claim?.let { if (it.dev.deviceName == d.deviceName) return; handBack(it, true) }          // the answer may come after another device was chosen
        val conn = um?.openDevice(d) ?: run { fail(d, "The device could not be opened"); return }
        val raw = conn.rawDescriptors; val plan = raw?.let { Native.usbPlan(conn.fileDescriptor, it) }
        if (plan == null) { conn.close(); fail(d, "No audio format this app can play directly"); return }
        // The control interface belongs to the claim: as long as Android holds it, it keeps the clock and the MIDI side of the device,
        // and any notification sound would stop our stream. It takes the MIDI ports with it, DirectMidi brings them back.
        Midi.directBegin(d); quietUntil = SystemClock.uptimeMillis() + 3000
        val got = ArrayList<UsbInterface>()
        for (n in listOf(plan[1], plan[2], plan[10]).filter { it >= 0 }.distinct()) {
            val i = (0 until d.interfaceCount).map { d.getInterface(it) }.filter { it.id == n }.minByOrNull { it.alternateSetting }
            if (i == null || !conn.claimInterface(i, true)) { giveBack(conn, got, true); Midi.directEnd(); fail(d, "Another app holds the device"); return }
            got.add(i)
        }
        val real = Native.usbSetup(plan); if (real == null) { giveBack(conn, got, true); Midi.directEnd(); fail(d, "The device refused the audio format"); return }
        val c = Claim(d, conn, got, real); claim = c
        c.midi = runCatching { DirectMidi.open(um!!, d, raw) { h.post { if (claim === c) { c.midi?.close(); c.midi = null; Midi.directLink(null) } } } }.onFailure { Log.w(TAG, "usb: no direct MIDI", it) }.getOrNull(); Midi.directLink(c.midi)
        if (!Native.usbStart(real)) { val why = Native.usbError(); handBack(c, true); fail(d, "The device did not start: " + why.ifEmpty { "no answer" }); return }
        failed.remove(key(d)); Log.i(TAG, "usb: playing directly on ${name(d)} at ${real[22]} Hz"); watch(c)
    }
    /** The native side has already gone back to the phone by itself when it reports an error here. */
    private fun watch(c: Claim) { h.postDelayed({ if (claim === c) { val e = Native.usbError(); if (e.isEmpty()) watch(c) else { quiet(); h.postDelayed({ if (claim === c) { handBack(c, true); fail(c.dev, "Stopped: $e"); update() } }, 400) } } }, WATCH_MS) }     // a pulled cable is reported by Android in the meantime
    /** MIDI first, then the pump, then the reset on the descriptor that is still open, then the release. */
    private fun handBack(c: Claim, reset: Boolean) {
        quietUntil = SystemClock.uptimeMillis() + 3000; Midi.directLink(null); c.midi?.close(); c.midi = null
        Native.usbStop()
        claim = null; if (reset) noAutoUntil = SystemClock.uptimeMillis() + 5000; giveBack(c.conn, c.ifaces, reset); Midi.directEnd()
    }
    /** The reset makes the kernel bind its audio driver again, without it Android would not see the device before it is plugged in anew. */
    private fun giveBack(conn: UsbDeviceConnection, ifaces: List<UsbInterface>, reset: Boolean) {
        if (reset && ifaces.isNotEmpty() && !Native.usbReset(conn.fileDescriptor)) Log.w(TAG, "usb: reset refused")
        ifaces.forEach { runCatching { conn.releaseInterface(it) } }; runCatching { conn.close() }
    }
}
