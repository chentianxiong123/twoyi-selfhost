package io.androidcontainer.localsf;

import android.app.Activity;
import android.app.Instrumentation;
import android.os.Bundle;
import android.os.PowerManager;

/** Bounded, screen-independent Android 13 bootstrap, in the regular APK process. */
public final class SystemBoot extends Instrumentation {
    private GuestSession session;
    private String duration = "60";

    @Override public void onCreate(Bundle args) {
        super.onCreate(args);
        if (args != null) duration = args.getString("seconds", "60");
        start();
    }

    @Override public void onStart() {
        Bundle result = new Bundle();
        boolean survived = false;
        PowerManager.WakeLock cpu = null;
        try {
            int seconds = Integer.parseInt(duration);
            if (seconds < 30 || seconds > 180) throw new IllegalArgumentException("observation must be 30..180 seconds");
            // Only the bounded headless check keeps the CPU awake. The screen
            // stays off and the lock is released on both failure and success.
            cpu = getTargetContext().getSystemService(PowerManager.class)
                    .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "androidcontainer:SystemBoot");
            cpu.acquire((seconds + 45) * 1000L);
            runOnMainSync(() -> session = new GuestSession(getTargetContext()));
            survived = session.runSystem(seconds);
            result.putString("observation", survived ? "deadline reached" : "early exit");
        } catch (Exception e) {
            result.putString("error", e.toString());
        } finally { if (cpu != null && cpu.isHeld()) cpu.release(); }
        finish(survived ? Activity.RESULT_OK : Activity.RESULT_CANCELED, result);
    }
}
