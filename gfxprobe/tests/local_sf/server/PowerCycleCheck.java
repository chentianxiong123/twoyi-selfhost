package io.androidcontainer.server;

import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.PowerManager;
import android.os.SystemClock;
import android.view.Display;
import java.io.File;
import java.lang.reflect.Method;

/** Isolated development check: these are guest services, never host power calls. */
final class PowerCycleCheck {
    static void start() {
        Thread thread = new Thread(PowerCycleCheck::run, "ContainerPowerCheck");
        thread.setDaemon(true);
        thread.start();
    }

    private static void state(PowerManager power, Display display, boolean awake, long timeout) {
        long deadline = SystemClock.uptimeMillis() + timeout;
        while (power.isInteractive() != awake ||
                display.getState() != (awake ? Display.STATE_ON : Display.STATE_OFF)) {
            if (SystemClock.uptimeMillis() >= deadline)
                throw new IllegalStateException("guest display did not become " + (awake ? "on" : "off"));
            SystemClock.sleep(100);
        }
    }

    private static void run() {
        try {
            Method property = Class.forName("android.os.SystemProperties")
                    .getMethod("get", String.class, String.class);
            long deadline = SystemClock.uptimeMillis() + 90000;
            while (!"1".equals(property.invoke(null, "sys.boot_completed", "0"))) {
                if (SystemClock.uptimeMillis() >= deadline) return;
                SystemClock.sleep(100);
            }
            // system.py creates this only in the isolated b-test tree. Normal
            // desktop sessions never execute a sleep or wake request here.
            if (!new File("/data/check-colorfade").isFile()) return;
            Class<?> activity = Class.forName("android.app.ActivityThread");
            Object current = activity.getMethod("currentActivityThread").invoke(null);
            Context context = (Context) activity.getMethod("getSystemContext").invoke(current);
            PowerManager power = context.getSystemService(PowerManager.class);
            Display display = context.getSystemService(DisplayManager.class).getDisplay(0);
            Method sleep = PowerManager.class.getMethod("goToSleep", long.class, int.class, int.class);
            Method wake = PowerManager.class.getMethod("wakeUp", long.class, int.class, String.class);
            int timeout = PowerManager.class.getField("GO_TO_SLEEP_REASON_TIMEOUT").getInt(null);
            int application = PowerManager.class.getField("WAKE_REASON_APPLICATION").getInt(null);
            SystemClock.sleep(18000); // let HOME, permission and service checks finish
            state(power, display, true, 8000);
            for (int cycle = 1; cycle <= 3; ++cycle) {
                sleep.invoke(power, SystemClock.uptimeMillis(), timeout, 0);
                state(power, display, false, 8000);
                System.err.println("ContainerPowerCheck: cycle=" + cycle + " state=off");
                SystemClock.sleep(1200);
                wake.invoke(power, SystemClock.uptimeMillis(), application, "container:colorfade-check");
                state(power, display, true, 8000);
                System.err.println("ContainerPowerCheck: cycle=" + cycle + " state=on");
                SystemClock.sleep(1500);
            }
            // Also exercise the unforced 60-second inactivity path that
            // originally crashed ColorFade. No guest timeout setting changes.
            System.err.println("ContainerPowerCheck: waiting for idle timeout");
            state(power, display, false, 75000);
            System.err.println("ContainerPowerCheck: idle state=off");
            wake.invoke(power, SystemClock.uptimeMillis(), application, "container:colorfade-idle");
            state(power, display, true, 8000);
            System.err.println("ContainerPowerCheck: passed cycles=3 idle=1 state=on host-controls=0");
        } catch (Throwable e) {
            System.err.println("ContainerPowerCheck: failed " + e);
            e.printStackTrace();
        }
    }
}
