// SPDX-License-Identifier: GPL-3.0-only
// The other side of Android's services for tools/ui-test.py: a process of the shell's that talks to the app's MIDI port, or
// takes the sound away from it. After Stuk8's MidiPeer, by Dima Shostak (docs/PROVENANCE.md).
import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.media.midi.*;
import android.os.*;
import java.util.*;

public class Peer {
    static final List<long[]> heard = Collections.synchronizedList(new ArrayList<>());   // status, d1, d2, its time, when it came
    static void out(String f, Object... a) { System.out.println("PEER " + String.format(Locale.US, f, a)); System.out.flush(); }
    static void send(MidiInputPort p, long t, int... b) throws Exception { byte[] x = new byte[b.length]; for (int i = 0; i < b.length; i++) x[i] = (byte) b[i]; p.send(x, 0, x.length, t); }

    public static void main(String[] a) throws Exception {
        Looper.prepareMainLooper();
        Object at = Class.forName("android.app.ActivityThread").getMethod("systemMain").invoke(null);
        Context c = (Context) at.getClass().getMethod("getSystemContext").invoke(at);
        if (Build.VERSION.SDK_INT >= 31) c = c.createPackageContext("com.android.shell", 0);
        if (a[0].equals("focus")) { focus(c, a[1], Integer.parseInt(a[2])); System.exit(0); }
        if (a[0].equals("fingers")) { fingers(a); System.exit(0); }
        MidiManager m = (MidiManager) c.getSystemService(Context.MIDI_SERVICE); MidiDeviceInfo d = null;
        for (MidiDeviceInfo i : m.getDevices()) if ("Third Planet for Android".equals(i.getProperties().getString("manufacturer"))) d = i;
        if (d == null) { out("FAIL no Third Planet among the MIDI devices"); System.exit(1); }
        m.openDevice(d, dev -> new Thread(() -> {
            try {
                MidiInputPort in = dev.openInputPort(0); MidiOutputPort o = dev.openOutputPort(0);
                o.connect(new MidiReceiver() { @Override public void onSend(byte[] b, int off, int n, long t) { long now = System.nanoTime(); for (int i = 0; i < n; i++) if ((b[off + i] & 0x80) != 0) heard.add(new long[]{b[off + i] & 255, i + 1 < n ? b[off + i + 1] : -1, i + 2 < n ? b[off + i + 2] : -1, t, now}); } });
                Thread.sleep(300);
                if (a[0].equals("lead")) lead(in, Double.parseDouble(a[1]), Integer.parseInt(a[2])); else if (a[0].equals("listen")) listen(Double.parseDouble(a[1]), Integer.parseInt(a[2]));
                else if (a[0].equals("play")) { for (int i = 1; i < a.length; i++) { int n = Integer.parseInt(a[i]); send(in, 0, 0x90, n, 100); Thread.sleep(700); send(in, 0, 0x80, n, 0); Thread.sleep(150); } }
                in.close(); o.close(); Thread.sleep(200);
            } catch (Throwable e) { out("FAIL %s", e); }
            out("done"); System.exit(0);
        }).start(), new Handler(Looper.getMainLooper()));
        Looper.loop();
    }

    /** Clock, Start, some bars, Stop; the app's notes against this clock, by the times they are heard at. */
    static void lead(MidiInputPort p, double bpm, int bars) throws Exception {
        double per = 60e9 / bpm / 24; double at = System.nanoTime() + 50e6; double first = 0; int clocks = 48 + bars * 96;
        for (int i = 0; i < clocks; i++) {
            if (i == 48) { send(p, (long) at, 0xFA); first = at; heard.clear(); }
            send(p, (long) at, 0xF8); at += per; long w = (long) at - 15_000_000L - System.nanoTime(); if (w > 0) Thread.sleep(w / 1_000_000L, (int) (w % 1_000_000L));
        }
        send(p, (long) at, 0xFC); Thread.sleep(400); int after = 0, over = 0; double lastAfter = 0; List<Double> e = new ArrayList<>(); double sum = 0, worst = 0; int echo = 0;
        for (long[] h : new ArrayList<>(heard)) {
            if (h[0] >= 0xF8) echo++; if ((h[0] & 0xF0) != 0x90 || h[2] == 0) continue; if (h[3] > at + 10e6) { over++; lastAfter = Math.max(lastAfter, (h[3] - at) / 1e6); if (h[3] > at + 250e6) after++; continue; }
            double x = (h[3] - first) / (per * 6), r = (x - Math.rint(x)) * per * 6 / 1e6; if (h[3] < first + 1.5e9) continue; e.add(r); sum += r; worst = Math.max(worst, Math.abs(r)); }
        double mean = e.isEmpty() ? 0 : sum / e.size(), sd = 0; for (double r : e) sd += (r - mean) * (r - mean); sd = e.isEmpty() ? 0 : Math.sqrt(sd / e.size());
        out("%s led %.1f BPM: %d notes, off the grid by %.2f ms on average, spread %.2f, worst %.2f; %d notes after Stop that were on their way (the last %.0f ms), %d later than that, %d clocks sent back", e.size() > 20 && Math.abs(mean) < 12 && sd < 6 && after == 0 && echo == 0 ? "ok" : "FAIL", bpm, e.size(), mean, sd, worst, over, lastAfter, after, echo);
    }
    /** The app's clock: even, at its tempo, with Start and Stop where they belong. */
    static void listen(double bpm, int sec) throws Exception {
        out("listens"); Thread.sleep(sec * 1000L); long last = 0; double sum = 0, worst = 0; int k = 0, starts = 0, stops = 0, notes = 0, late = 0; Set<Long> on = new HashSet<>();
        for (long[] h : new ArrayList<>(heard)) {
            if (h[0] == 0xFA) { starts++; last = 0; } else if (h[0] == 0xFC) stops++;
            else if (h[0] == 0xF8) { if (last != 0) { double x = (h[3] - last) / 1e6; sum += x; k++; worst = Math.max(worst, Math.abs(x - 2500 / bpm)); } last = h[3]; if (h[4] > h[3] + 1_000_000L) late++; }
            else if ((h[0] & 0xF0) == 0x90) { notes++; on.add(h[0] << 8 | h[1]); } else if ((h[0] & 0xF0) == 0x80) on.remove((h[0] | 0x10) << 8 | h[1]); else if (h[1] == 123) on.removeIf(x -> (x >> 8 & 15) == (h[0] & 15));
        }
        double mean = k > 0 ? sum / k : 0;
        out("%s clock: %d, %.3f BPM, worst step %.3f ms off, %d late; %d Start, %d Stop; %d notes, %d still on", k > 50 && Math.abs(2500 / mean - bpm) < 0.1 && worst < (Build.VERSION.SDK_INT < 27 ? 1.0 : 0.3) && starts == 1 && stops == 1 && notes > 5 && on.isEmpty() && late * 20 < k ? "ok" : "FAIL", k, mean > 0 ? 2500 / mean : 0, worst, late, starts, stops, notes, on.size());
    }
    /** Several fingers at once, which `input` cannot do: fingers MS x y x y ... go down one after another, stay, and come up. */
    static void fingers(String[] a) throws Exception {
        Object im; try { im = Class.forName("android.hardware.input.InputManagerGlobal").getMethod("getInstance").invoke(null); } catch (ClassNotFoundException e) { im = Class.forName("android.hardware.input.InputManager").getMethod("getInstance").invoke(null); }
        java.lang.reflect.Method put = im.getClass().getMethod("injectInputEvent", android.view.InputEvent.class, int.class); int n = (a.length - 2) / 2; long t0 = SystemClock.uptimeMillis();
        android.view.MotionEvent.PointerProperties[] p = new android.view.MotionEvent.PointerProperties[n]; android.view.MotionEvent.PointerCoords[] c = new android.view.MotionEvent.PointerCoords[n];
        for (int i = 0; i < n; i++) { p[i] = new android.view.MotionEvent.PointerProperties(); p[i].id = i; p[i].toolType = android.view.MotionEvent.TOOL_TYPE_FINGER; c[i] = new android.view.MotionEvent.PointerCoords(); c[i].x = Float.parseFloat(a[2 + 2 * i]); c[i].y = Float.parseFloat(a[3 + 2 * i]); c[i].pressure = 1; c[i].size = 1; }
        for (int k = 0; k < 2 * n; k++) {
            boolean down = k < n; int i = down ? k : 2 * n - 1 - k, many = i + 1; if (k == n) Thread.sleep(Long.parseLong(a[1]));
            int act = many == 1 ? (down ? 0 : 1) : (down ? 5 : 6) | i << 8;
            android.view.MotionEvent e = android.view.MotionEvent.obtain(t0, SystemClock.uptimeMillis(), act, many, p, c, 0, 0, 1, 1, 0, 0, android.view.InputDevice.SOURCE_TOUCHSCREEN, 0); put.invoke(im, e, 2); Thread.sleep(40);
        }
        out("done");
    }
    static void focus(Context c, String how, int sec) throws Exception {
        AudioManager am = (AudioManager) c.getSystemService(Context.AUDIO_SERVICE);
        AudioFocusRequest r = new AudioFocusRequest.Builder(how.equals("call") ? AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_EXCLUSIVE : AudioManager.AUDIOFOCUS_GAIN).setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build()).setOnAudioFocusChangeListener(x -> { lost += x < 0 ? 1 : 0; }, focusThread()).build();
        out("focus %s: %d", how, am.requestAudioFocus(r)); Thread.sleep(sec * 1000L); out("%s", lost > 0 ? "FAIL the focus was taken back" : "ok the focus was kept"); am.abandonAudioFocusRequest(r); Thread.sleep(200); out("done");
    }
    static volatile int lost = 0;
    static Handler focusThread() { HandlerThread t = new HandlerThread("focus"); t.start(); return new Handler(t.getLooper()); }
}
