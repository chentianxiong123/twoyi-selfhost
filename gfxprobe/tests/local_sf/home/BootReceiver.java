package io.androidcontainer.home;

import android.app.AlarmManager;
import android.app.appsearch.AppSearchManager;
import android.app.appsearch.AppSearchSession;
import android.app.appsearch.SearchResults;
import android.app.appsearch.SearchSpec;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.os.SystemClock;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import java.io.File;
import java.util.concurrent.Executor;

/** Observes the framework broadcast; never sets boot properties. */
public final class BootReceiver extends BroadcastReceiver {
    static boolean bootCompleted;
    @Override public void onReceive(Context context, Intent intent) {
        Log.i("ContainerHome", "received " + intent.getAction());
        UserCheck.receive(context, intent);
        if (Intent.ACTION_BOOT_COMPLETED.equals(intent.getAction())) bootCompleted = true;
        if (Intent.ACTION_BOOT_COMPLETED.equals(intent.getAction()) &&
                new File("/data/check-power-sync").isFile())
            new Thread(() -> PowerSyncCheck.run(context), "guest-power-sync-check").start();
        if (Intent.ACTION_BOOT_COMPLETED.equals(intent.getAction()) &&
                new File("/data/check-jobs").isFile())
            new Thread(() -> JobCheckService.check(context), "guest-job-check").start();
        // Only the isolated offscreen runner requests these cross-process checks.
        if (!Intent.ACTION_BOOT_COMPLETED.equals(intent.getAction()) ||
                !new File("/data/check-services").isFile()) return;
        new Thread(NetworkCheck::run, "guest-network-check").start();
        new Thread(PolicyCheck::run, "guest-policy-check").start();
        new Thread(() -> ConnectivityCheck.run(context), "guest-connectivity-check").start();
        new Thread(() -> StatsCheck.run(context), "guest-stats-check").start();
        new Thread(() -> TetheringCheck.run(context), "guest-tethering-check").start();
        new Thread(() -> WifiCheck.run(context), "guest-wifi-check").start();
        new Thread(() -> ProcessCheck.run(context), "guest-process-check").start();
        new Thread(PropertyCheck::run, "guest-property-check").start();
        new Thread(() -> LockCheck.run(context), "guest-lock-check").start();
        new Thread(() -> NotificationCheck.run(context), "guest-notification-check").start();
        new Thread(() -> AppOpsCheck.run(context), "guest-appops-check").start();
        InputDevice keyboard = InputDevice.getDevice(KeyCharacterMap.VIRTUAL_KEYBOARD);
        if (keyboard != null && keyboard.isVirtual() && keyboard.supportsSource(InputDevice.SOURCE_KEYBOARD)) {
            KeyCharacterMap map = keyboard.getKeyCharacterMap();
            Log.i("ContainerHome", "virtual keyboard=" + keyboard.getName() + " A=" +
                    map.get(KeyEvent.KEYCODE_A, 0) + " shift+A=" + map.get(KeyEvent.KEYCODE_A, KeyEvent.META_SHIFT_ON));
        }
        long deadline = SystemClock.elapsedRealtime() + 5500;
        context.getSystemService(AlarmManager.class).set(AlarmManager.ELAPSED_REALTIME,
                deadline, "ContainerHome", () -> Log.i("ContainerHome", "alarm lateMs=" +
                        (SystemClock.elapsedRealtime() - deadline)), null);
        Executor main = context.getMainExecutor();
        context.getSystemService(AppSearchManager.class).createSearchSession(
                new AppSearchManager.SearchContext.Builder("service_test").build(), main, opened -> {
                    if (!opened.isSuccess()) {
                        Log.e("ContainerHome", "AppSearch open: " + opened.getErrorMessage());
                        return;
                    }
                    AppSearchSession session = opened.getResultValue();
                    SearchResults results = session.search("container", new SearchSpec.Builder().build());
                    results.getNextPage(main, page -> {
                        try (session; results) {
                            if (page.isSuccess()) Log.i("ContainerHome", "AppSearch hits=" + page.getResultValue().size());
                            else Log.e("ContainerHome", "AppSearch query: " + page.getErrorMessage());
                        }
                    });
                });
    }
}
