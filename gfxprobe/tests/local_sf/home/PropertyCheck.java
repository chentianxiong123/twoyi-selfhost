// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.util.Log;
import java.io.IOException;
import java.lang.reflect.Method;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

/** Exercise property connections while other threads translate Unix addresses. */
final class PropertyCheck {
    static void run() {
        try {
            Class<?> properties = Class.forName("android.os.SystemProperties");
            Method set = properties.getMethod("set", String.class, String.class);
            Method get = properties.getMethod("get", String.class);
            CountDownLatch start = new CountDownLatch(1), done = new CountDownLatch(8);
            AtomicReference<Throwable> failure = new AtomicReference<>();
            for (int slot = 0; slot < 8; slot++) {
                final int worker = slot;
                new Thread(() -> {
                    try {
                        start.await();
                        for (int i = 0; i < (worker < 4 ? 250 : 1000) && failure.get() == null; i++) {
                            if (worker < 4) {
                                String key = "debug.container.propertycheck." + worker;
                                String value = Integer.toString(i);
                                set.invoke(null, key, value);
                                if (!value.equals(get.invoke(null, key)))
                                    throw new IllegalStateException("Property readback differs");
                            } else {
                                try (LocalSocket socket = new LocalSocket()) {
                                    try {
                                        socket.connect(new LocalSocketAddress("/data/propertycheck-missing-" + worker,
                                                LocalSocketAddress.Namespace.FILESYSTEM));
                                    } catch (IOException expected) { continue; }
                                    throw new IllegalStateException("Connected to an absent guest socket");
                                }
                            }
                        }
                    } catch (Throwable error) { failure.compareAndSet(null, error); }
                    finally { done.countDown(); }
                }, "guest-property-" + slot).start();
            }
            start.countDown();
            if (!done.await(25, TimeUnit.SECONDS)) throw new IllegalStateException("Property test timed out");
            if (failure.get() != null) throw new IllegalStateException("Concurrent socket translation failed", failure.get());
            Log.i("ContainerHome", "property writes=1000 readbacks=1000 absent-sockets=4000 threads=8 passed");
        } catch (Exception error) { Log.e("ContainerHome", "socket/property check failed", error); }
    }
}
