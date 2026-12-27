// SPDX-License-Identifier: GPL-3.0-only
// After Stuk8's, by Dima Shostak (docs/PROVENANCE.md).
package app.thirdplanet

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import android.util.Log

/** Keeps the piece playing while the app is not on the screen. Its notification stops it. */
class PlaybackService : Service() {
    // With Oboe the audio system keeps the processor awake; it knows nothing of direct USB, nor of a piece that waits for a clock.
    private val awake by lazy { getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "thirdplanet:playing").apply { setReferenceCounted(false) } }
    override fun onBind(i: Intent?): IBinder? = null
    override fun onStartCommand(i: Intent?, flags: Int, id: Int): Int {
        if (i?.action == STOP) { Player.stopped(); return START_NOT_STICKY }
        val nm = getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(NotificationChannel(CHANNEL, getString(R.string.channel), NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java).setAction(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK), PendingIntent.FLAG_IMMUTABLE)
        val stop = PendingIntent.getService(this, 1, Intent(this, PlaybackService::class.java).setAction(STOP), PendingIntent.FLAG_IMMUTABLE)
        val n = Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.ic_stat).setContentTitle(getString(R.string.app_name)).setContentText(getString(R.string.playing)).setContentIntent(open)
            .setOngoing(true).setShowWhen(false).setCategory(Notification.CATEGORY_TRANSPORT).setVisibility(Notification.VISIBILITY_PUBLIC).setColor(0xFFE2553F.toInt())
            .addAction(Notification.Action.Builder(null, getString(R.string.stop), stop).build()).build()
        if (Build.VERSION.SDK_INT >= 29) startForeground(1, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK) else startForeground(1, n)
        @android.annotation.SuppressLint("WakelockTimeout") if (wanted) awake.acquire()
        live = this
        if (!wanted) stopSelf()                                  // (stopped before this call arrived)
        return START_NOT_STICKY
    }
    override fun onDestroy() { if (awake.isHeld) awake.release(); if (live === this) live = null; Player.serviceGone() }
    override fun onTaskRemoved(i: Intent?) { Player.stopped() }   // (swiped away: that means off)

    companion object {
        private const val CHANNEL = "playing"; private const val STOP = "app.thirdplanet.STOP"
        // Main thread only. Android kills an app whose service is stopped between startForegroundService() and startForeground():
        // one that is still starting stops itself in onStartCommand().
        private var wanted = false; private var live: PlaybackService? = null
        fun start(c: Context): Boolean = runCatching { wanted = true; c.startForegroundService(Intent(c, PlaybackService::class.java)) }.onFailure { wanted = false; Log.w("thirdplanet", "no foreground service", it) }.isSuccess
        fun stop() { wanted = false; live?.stopSelf() }
    }
}
