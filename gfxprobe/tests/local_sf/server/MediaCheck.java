// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.content.Context;
import android.media.MediaRoute2Info;
import android.media.MediaRouter;
import android.media.session.MediaSession;
import android.media.session.MediaSessionManager;
import android.os.Handler;
import android.os.IBinder;
import android.os.Parcel;
import android.os.SystemClock;
import java.io.File;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.function.BooleanSupplier;

/** One explicit candidate-only check; normal sessions never create a media session here. */
final class MediaCheck {
    static void start() {
        if (!new File("/data/check-media").isFile()) return;
        Thread thread = new Thread(MediaCheck::run, "guest-media-check");
        thread.setDaemon(true);
        thread.start();
    }

    private static void await(BooleanSupplier condition, String description) {
        long deadline = SystemClock.uptimeMillis() + 10000;
        while (!condition.getAsBoolean()) {
            if (SystemClock.uptimeMillis() >= deadline) throw new IllegalStateException(description);
            SystemClock.sleep(50);
        }
    }

    private static int transaction(String name) throws ReflectiveOperationException {
        var field = Class.forName("android.media.IAudioService$Stub")
                .getDeclaredField("TRANSACTION_" + name);
        field.setAccessible(true);
        return field.getInt(null);
    }

    @SuppressWarnings("unchecked") private static void run() {
        try {
            var property = Class.forName("android.os.SystemProperties").getMethod("get", String.class);
            long deadline = SystemClock.uptimeMillis() + 90000;
            while (!"1".equals(property.invoke(null, "sys.boot_completed"))) {
                if (SystemClock.uptimeMillis() >= deadline) throw new IllegalStateException("media boot timeout");
                SystemClock.sleep(100);
            }
            Class<?> activity = Class.forName("android.app.ActivityThread");
            Context context = (Context) activity.getMethod("getSystemContext").invoke(
                    activity.getMethod("currentActivityThread").invoke(null));
            MediaSessionManager manager = context.getSystemService(MediaSessionManager.class);
            AtomicInteger changes = new AtomicInteger();
            MediaSessionManager.OnActiveSessionsChangedListener listener = list -> changes.incrementAndGet();
            manager.addOnActiveSessionsChangedListener(listener, null, new Handler(context.getMainLooper()));
            MediaSession session = new MediaSession(context, "container-state-check");
            try {
                session.setActive(true);
                await(() -> manager.getActiveSessions(null).stream().anyMatch(
                        controller -> controller.getSessionToken().equals(session.getSessionToken())),
                        "real active media session missing");
                await(() -> changes.get() > 0, "media session callback missing");
            } finally { session.release(); }
            await(() -> manager.getActiveSessions(null).stream().noneMatch(
                    controller -> controller.getSessionToken().equals(session.getSessionToken())),
                    "released media session retained");
            manager.removeOnActiveSessionsChangedListener(listener);
            if (context.getSystemService(MediaRouter.class) == null)
                throw new IllegalStateException("legacy media router missing");
            Class<?> router = Class.forName("android.media.MediaRouter2Manager");
            Object routing = router.getMethod("getInstance", Context.class).invoke(null, context);
            var allRoutes = router.getMethod("getAllRoutes");
            List<MediaRoute2Info> routes;
            do {
                routes = (List<MediaRoute2Info>) allRoutes.invoke(routing);
                if (routes.isEmpty()) SystemClock.sleep(50);
            } while (routes.isEmpty() && SystemClock.uptimeMillis() < deadline);
            if (routes.size() != 1 || routes.get(0).getConnectionState() != 0 ||
                    routes.get(0).getVolume() != 0 || routes.get(0).getVolumeMax() != 0)
                throw new IllegalStateException("disconnected zero-volume default route required: " + routes);
            IBinder audio = (IBinder) Class.forName("android.os.ServiceManager")
                    .getMethod("getService", String.class).invoke(null, "audio");
            Parcel request = Parcel.obtain(), response = Parcel.obtain();
            try {
                request.writeInterfaceToken("android.media.IAudioService");
                if (audio.transact(transaction("setStreamVolume"), request, response, 0))
                    throw new IllegalStateException("unsupported audio mutation acknowledged");
            } finally { request.recycle(); response.recycle(); }
            System.err.println("ContainerMediaCheck: passed active-session=1 listener=1 release=1 legacy-router=1 disconnected-route=1 mutation-unsupported=1");
        } catch (Throwable error) {
            System.err.println("ContainerMediaCheck: failed " + error);
            error.printStackTrace();
        }
    }
}
