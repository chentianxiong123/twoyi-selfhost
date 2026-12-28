package io.androidcontainer.localsf;

import android.app.Activity;
import android.app.Instrumentation;
import android.os.Bundle;

/** Bounded, screen-independent Android 13 bootstrap, in the regular APK process. */
public final class SystemBoot extends Instrumentation {
    private GuestSession session;

    @Override public void onCreate(Bundle args) {
        super.onCreate(args);
        start();
    }

    @Override public void onStart() {
        Bundle result = new Bundle();
        boolean survived = false;
        try {
            runOnMainSync(() -> session = new GuestSession(getTargetContext()));
            survived = session.runSystem();
            result.putString("observation", survived ? "deadline reached" : "early exit");
        } catch (Exception e) {
            result.putString("error", e.toString());
        }
        finish(survived ? Activity.RESULT_OK : Activity.RESULT_CANCELED, result);
    }
}
