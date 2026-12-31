// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.localsf;

import android.content.Context;
import android.net.*;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;
import io.androidcontainer.network.NetworkSnapshot;
import java.nio.file.Path;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Read-only projection of this APK's default network. Never controls host networking. */
final class HostNetwork implements AutoCloseable {
    private final ConnectivityManager manager;
    private final HandlerThread thread = new HandlerThread("container-network");
    private final Handler handler;
    private final Path path;
    private Network network;
    private NetworkCapabilities caps;
    private LinkProperties links;
    private boolean blocked = true, closed;
    private long serial;
    private final ConnectivityManager.NetworkCallback callback = new ConnectivityManager.NetworkCallback() {
        @Override public void onAvailable(Network n) {
            network = n; caps = null; links = null; blocked = true; publish();
        }
        @Override public void onCapabilitiesChanged(Network n, NetworkCapabilities c) {
            if (n.equals(network)) { caps = c; publish(); }
        }
        @Override public void onLinkPropertiesChanged(Network n, LinkProperties lp) {
            if (n.equals(network)) { links = lp; publish(); }
        }
        @Override public void onBlockedStatusChanged(Network n, boolean value) {
            if (n.equals(network)) { blocked = value; publish(); }
        }
        @Override public void onLost(Network n) {
            if (n.equals(network)) { network = null; caps = null; links = null; publish(); }
        }
    };

    HostNetwork(Context context, Path root) {
        path = root.resolve("data/host-network");
        manager = context.getSystemService(ConnectivityManager.class);
        thread.start(); handler = new Handler(thread.getLooper());
        manager.registerDefaultNetworkCallback(callback, handler);
        handler.post(new Runnable() {
            @Override public void run() {
                if (closed) return;
                publish(); handler.postDelayed(this, 2000);
            }
        });
    }

    private void publish() {
        try {
            NetworkSnapshot.capture(++serial, network, caps, links, blocked).write(path);
        } catch (Exception e) { Log.e("ACLocal", "host network snapshot failed", e); }
    }

    @Override public void close() {
        manager.unregisterNetworkCallback(callback);
        CountDownLatch done = new CountDownLatch(1);
        handler.post(() -> {
            closed = true; network = null; caps = null; links = null;
            try { publish(); } finally { thread.quitSafely(); done.countDown(); }
        });
        try {
            if (!done.await(2, TimeUnit.SECONDS))
                throw new IllegalStateException("Network observer did not stop");
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt(); throw new IllegalStateException("Network observer interrupted", e);
        }
    }
}
