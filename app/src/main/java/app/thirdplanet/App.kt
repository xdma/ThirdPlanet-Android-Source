// SPDX-License-Identifier: GPL-3.0-only
package app.thirdplanet

import android.app.Application

class App : Application() {
    override fun onCreate() {
        super.onCreate()
        Prefs.open(this)
    }
}
