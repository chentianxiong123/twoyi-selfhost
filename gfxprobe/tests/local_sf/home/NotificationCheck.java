// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.Manifest;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.content.Context;
import android.content.pm.PackageManager;
import android.os.IBinder;
import android.os.Parcel;
import android.os.Process;
import android.os.SystemClock;
import android.service.notification.StatusBarNotification;
import android.util.Log;
import java.io.File;
import java.io.FileReader;
import java.io.BufferedReader;

/** Ordinary guest app exercising the real public notification Binder service. */
final class NotificationCheck {
    private static final String CHANNEL = "container-notification-check";
    private static final String TAG = "container-check";
    private static final int ID = 33013;
    private interface Operation { void run() throws Exception; }
    private interface Payload { void write(Parcel data); }

    private static void denied(Operation operation) throws Exception {
        try { operation.run(); }
        catch (SecurityException expected) { return; }
        throw new IllegalStateException("Unauthorized notification operation succeeded");
    }

    private static void denied(IBinder service, int code, Payload payload) throws Exception {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken("android.app.INotificationManager");
            payload.write(data);
            if (!service.transact(code, data, reply, 0)) throw new IllegalStateException("Unknown notification operation");
            denied(reply::readException);
        } finally { data.recycle(); reply.recycle(); }
    }

    private static Notification build(Context context, String title) {
        return new Notification.Builder(context, CHANNEL)
                .setSmallIcon(android.R.drawable.ic_dialog_info)
                .setContentTitle(title).setContentText("Public Android 13 notification service")
                .setOnlyAlertOnce(true).build();
    }

    private static void await(NotificationManager manager, String title) throws Exception {
        long deadline = SystemClock.elapsedRealtime() + 8000;
        do {
            StatusBarNotification found = null;
            for (StatusBarNotification item : manager.getActiveNotifications())
                if (item.getId() == ID && TAG.equals(item.getTag())) {
                    if (found != null) throw new IllegalStateException("Duplicate notification record");
                    found = item;
                }
            if (title == null && found == null) return;
            if (title != null && found != null &&
                    "io.androidcontainer.home".equals(found.getPackageName()) &&
                    found.getUid() == Process.myUid() &&
                    CHANNEL.equals(found.getNotification().getChannelId()) &&
                    title.contentEquals(found.getNotification().extras.getCharSequence(Notification.EXTRA_TITLE, "")))
                return;
            Thread.sleep(80);
        } while (SystemClock.elapsedRealtime() < deadline);
        throw new IllegalStateException("Notification state not reached: " + title);
    }

    private static void published(String state) throws Exception {
        long deadline = SystemClock.elapsedRealtime() + 8000;
        File marker = new File("/data/notification-check-state");
        do {
            if (marker.isFile()) try (BufferedReader reader = new BufferedReader(new FileReader(marker))) {
                String observed = reader.readLine();
                if (state.equals(observed)) return;
                if ("failed".equals(observed)) throw new IllegalStateException("System publication check failed");
            }
            Thread.sleep(40);
        } while (SystemClock.elapsedRealtime() < deadline);
        throw new IllegalStateException("Real published notification state not reached: " + state);
    }

    static void run(Context context) {
        NotificationManager manager = context.getSystemService(NotificationManager.class);
        try {
            if (context.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED ||
                    !manager.areNotificationsEnabled() || manager.isNotificationPolicyAccessGranted())
                throw new IllegalStateException("Unexpected notification fixture permissions");
            int zen = manager.getCurrentInterruptionFilter();
            NotificationChannel channel = new NotificationChannel(CHANNEL, "Notification check",
                    NotificationManager.IMPORTANCE_HIGH);
            // Request real effects: the visual-only service must handle their
            // absent backends while preserving publication and record updates.
            channel.enableVibration(true);
            channel.enableLights(true);
            manager.createNotificationChannel(channel);
            NotificationChannel read = manager.getNotificationChannel(CHANNEL);
            if (read == null || read.getImportance() != NotificationManager.IMPORTANCE_HIGH ||
                    !read.shouldVibrate() || !read.shouldShowLights())
                throw new IllegalStateException("Notification channel roundtrip failed");
            manager.notify(TAG, ID, build(context, "container-posted"));
            published("posted");
            await(manager, "container-posted");
            manager.notify(TAG, ID, build(context, "container-updated"));
            published("updated");
            await(manager, "container-updated");

            IBinder service = (IBinder) Class.forName("android.os.ServiceManager")
                    .getMethod("checkService", String.class).invoke(null, "notification");
            if (service == null || !"android.app.INotificationManager".equals(service.getInterfaceDescriptor()))
                throw new IllegalStateException("Missing public notification endpoint");
            String pkg = context.getPackageName();
            int uid = Process.myUid();
            // Transaction IDs/layouts checked against the pinned public QPR3
            // Stub. Raw Binder reaches real permission gates without hidden-
            // API reflection restrictions masking them as NoSuchMethodException.
            denied(service, 17, p -> { p.writeString(pkg); p.writeInt(uid); p.writeInt(0); });
            denied(service, 50, p -> { p.writeString(pkg); p.writeInt(uid); p.writeInt(0); });
            denied(service, 64, p -> p.writeString(pkg));
            denied(service, 126, p -> { p.writeString(pkg); p.writeInt(1); });
            denied(() -> manager.setInterruptionFilter(NotificationManager.INTERRUPTION_FILTER_NONE));
            denied(service, 8, p -> { p.writeString("android"); p.writeString("android");
                p.writeString(TAG); p.writeInt(ID); p.writeInt(0); });
            denied(service, 7, p -> { p.writeString("android"); p.writeString("android");
                p.writeString(TAG); p.writeInt(ID); p.writeInt(1);
                build(context, "spoofed").writeToParcel(p, 0); p.writeInt(0); });
            await(manager, "container-updated");
            if (zen != manager.getCurrentInterruptionFilter() || !manager.areNotificationsEnabled())
                throw new IllegalStateException("Unauthorized request changed notification policy");
            manager.cancel(TAG, ID);
            published("removed");
            await(manager, null);
            manager.deleteNotificationChannel(CHANNEL);
            if (manager.getNotificationChannel(CHANNEL) != null)
                throw new IllegalStateException("Notification channel deletion failed");
            Log.i("ContainerHome", "notifications channel=1 post=1 update=1 cancel=1 delete=1 unauthorized=7 zen-unchanged=1 passed");
        } catch (Exception error) { Log.e("ContainerHome", "notification check failed", error); }
        finally {
            try { manager.cancel(TAG, ID); manager.deleteNotificationChannel(CHANNEL); }
            catch (RuntimeException error) { Log.e("ContainerHome", "notification cleanup failed", error); }
        }
    }
}
