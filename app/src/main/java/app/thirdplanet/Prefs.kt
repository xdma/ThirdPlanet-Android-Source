// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet

import android.content.Context
import android.content.SharedPreferences

/** The phone's own settings. The instrument's are in its session (Store). */
object Prefs {
    private lateinit var p: SharedPreferences
    fun open(c: Context) { p = c.getSharedPreferences("app", Context.MODE_PRIVATE) }

    var background by Flag("background", true)          // plays on while another app is in front
    var playOnOpen by Flag("playOnOpen", false)         // starts by itself, as the FM-1 does at power-on
    var keepAwake by Flag("keepAwake", true)            // the screen stays on while it plays
    var clockOut by Flag("clockOut", false)
    var clockIn by Number("clockInMs", 0)               // ms, + later
    var clockOutMs by Number("clockOutMs", 0)
    var bursts by Number("bursts", 0)                   // the phone's buffer, 0 automatic
    var usbDepth by Number("usbDepth", 0)               // direct USB, ms, 0 automatic
    var page by Number("page", 0)
    var bank by Number("bank", 0)
    var pads by Flag("pads", true)
    var askedNotifications by Flag("askedNotifications", false)

    class Flag(private val key: String, private val def: Boolean) {
        operator fun getValue(o: Any?, q: Any?) = p.getBoolean(key, def)
        operator fun setValue(o: Any?, q: Any?, v: Boolean) = p.edit().putBoolean(key, v).apply()
    }
    class Number(private val key: String, private val def: Int) {
        operator fun getValue(o: Any?, q: Any?) = p.getInt(key, def)
        operator fun setValue(o: Any?, q: Any?, v: Int) = p.edit().putInt(key, v).apply()
    }
}
