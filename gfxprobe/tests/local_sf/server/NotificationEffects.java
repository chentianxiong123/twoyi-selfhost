// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.UserHandle;
import android.os.SystemClock;
import android.service.notification.StatusBarNotification;
import java.io.File;
import java.io.FileOutputStream;
import java.util.List;

/** Visual guest notifications, without an audio, vibrator or hardware LED backend. */
public final class NotificationEffects {
    private static boolean configured;

    private NotificationEffects() {}

    private static void systemOnly() {
        if (Binder.getCallingUid() != 1000)
            throw new SecurityException("Guest system identity required for notification profile");
    }

    private static void set(Object service, String name, Object value) throws ReflectiveOperationException {
        var field = service.getClass().getDeclaredField(name);
        field.setAccessible(true);
        field.set(service, value);
    }

    public static synchronized void configure(Object service) throws ReflectiveOperationException {
        systemOnly();
        if (configured || !"visual-user0-v1".equals(Class.forName("android.os.SystemProperties")
                .getMethod("get", String.class).invoke(null, "ro.container.notifications")))
            throw new IllegalStateException("Explicit visual notification profile required");
        var check = Class.forName("android.os.ServiceManager").getMethod("checkService", String.class);
        AudioStatus.requireStatusOnly();
        var internal = service.getClass().getDeclaredField("mAudioManagerInternal");
        internal.setAccessible(true);
        if (internal.get(service) != null)
            throw new IllegalStateException("Unexpected guest AudioManagerInternal backend");
        for (String name : new String[] {"media.audio_flinger", "media.audio_policy", "vibrator_manager"})
            if (check.invoke(null, name) != null)
                throw new IllegalStateException("Unexpected notification effect backend: " + name);
        // The own IAudioService endpoint only reports disabled UI effects; it
        // cannot play audio. Let the public null-manager branch handle alert
        // accounting, rather than skipping the full buzz/ranking method.
        set(service, "mAudioManager", null);
        set(service, "mNotificationLight", null);
        set(service, "mAttentionLight", null);
        set(service, "mHasLight", false);
        configured = true;
        System.err.println("ContainerNotification: public=qpr3 profile=visual-user0-v1 audio-output=absent audio-status=own vibrator=absent hardware-led=0 zen=public");
    }

    /** Test setup uses the real guest permission manager; production grants nothing. */
    public static void phase(Object service, int phase) throws ReflectiveOperationException {
        if (phase != 600 || !new File("/data/check-services").isFile()) return;
        systemOnly();
        if (!configured) throw new IllegalStateException("Notification profile not configured");
        Context context = (Context) service.getClass().getMethod("getContext").invoke(service);
        PackageManager pm = context.getPackageManager();
        pm.getClass().getMethod("grantRuntimePermission", String.class, String.class, UserHandle.class)
                .invoke(pm, "io.androidcontainer.home", Manifest.permission.POST_NOTIFICATIONS,
                        UserHandle.getUserHandleForUid(0));
        if (pm.checkPermission(Manifest.permission.POST_NOTIFICATIONS, "io.androidcontainer.home")
                != PackageManager.PERMISSION_GRANTED)
            throw new IllegalStateException("Notification fixture permission grant failed");
        System.err.println("ContainerNotification: test-only guest HOME notification permission granted");
        new Thread(() -> observePublished(service), "guest-notification-observer").start();
    }

    private static void observed(String state) throws Exception {
        File temp = new File("/data/notification-check-state.tmp");
        try (FileOutputStream stream = new FileOutputStream(temp)) {
            stream.write(state.getBytes(java.nio.charset.StandardCharsets.US_ASCII));
        }
        if (!temp.renameTo(new File("/data/notification-check-state")))
            throw new IllegalStateException("Cannot publish notification observation");
    }

    /** getAppActiveNotifications also exposes queued records. Observe the real
     * published list under its platform lock before the app advances its test.
     * Granting HOME listener access would also grant Zen policy access on QPR3,
     * invalidating its ordinary-app permission checks, so no such grant is made.
     */
    private static void observePublished(Object service) {
        try {
            var lockField = service.getClass().getDeclaredField("mNotificationLock");
            var listField = service.getClass().getDeclaredField("mNotificationList");
            lockField.setAccessible(true);
            listField.setAccessible(true);
            Object lock = lockField.get(service);
            int state = 0;
            long deadline = SystemClock.elapsedRealtime() + 30000;
            while (state < 3 && SystemClock.elapsedRealtime() < deadline) {
                String title = null;
                synchronized (lock) {
                    for (Object record : (List<?>) listField.get(service)) {
                        StatusBarNotification item = (StatusBarNotification) record.getClass()
                                .getMethod("getSbn").invoke(record);
                        if (item.getId() == 33013 && "container-check".equals(item.getTag()) &&
                                "io.androidcontainer.home".equals(item.getPackageName())) {
                            if (title != null) throw new IllegalStateException("Duplicate published notification");
                            title = item.getNotification().extras.getString(android.app.Notification.EXTRA_TITLE);
                        }
                    }
                }
                if (state == 0 && "container-posted".equals(title)) { observed("posted"); state = 1; }
                else if (state == 1 && "container-updated".equals(title)) { observed("updated"); state = 2; }
                else if (state == 2 && title == null) { observed("removed"); state = 3; }
                else Thread.sleep(25);
            }
            if (state != 3) throw new IllegalStateException("Published notification state timed out: " + state);
            System.err.println("ContainerNotification: published-list post=1 update=1 remove=1 passed");
        } catch (Exception error) {
            System.err.println("ContainerNotification: published-list check failed: " + error);
            try { observed("failed"); } catch (Exception ignored) {}
        }
    }
}
