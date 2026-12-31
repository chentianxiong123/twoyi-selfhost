// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.content.Context;
import android.net.*;
import android.os.*;
import android.util.Log;
import java.io.File;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Independent app-process checks of the public connectivity ABI and callback delivery. */
final class ConnectivityCheck {
    private interface Payload { void write(Parcel data); }
    private static void denied(IBinder binder, int code, Payload payload, boolean malformed) throws Exception {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken("android.net.IConnectivityManager"); payload.write(data);
            if (!binder.transact(code, data, reply, 0)) throw new IllegalStateException("Unknown connectivity call");
            try { reply.readException(); }
            catch (SecurityException expected) { if (!malformed) return; throw expected; }
            catch (IllegalArgumentException expected) { if (malformed) return; throw expected; }
            throw new IllegalStateException("Connectivity request unexpectedly accepted");
        } finally { data.recycle(); reply.recycle(); }
    }

    private static final class Check extends ConnectivityManager.NetworkCallback {
        final CountDownLatch ready = new CountDownLatch(1);
        volatile String error;
        int stage;
        @Override public void onAvailable(Network network) { stage = 1; }
        @Override public void onCapabilitiesChanged(Network n, NetworkCapabilities c) {
            if (stage == 4) return;
            if (stage != 1) error = "capabilities callback order";
            stage = 2;
        }
        @Override public void onLinkPropertiesChanged(Network n, LinkProperties p) {
            if (stage == 4) return;
            if (stage != 2) error = "link properties callback order";
            stage = 3;
        }
        @Override public void onBlockedStatusChanged(Network n, boolean blocked) {
            if (stage == 4) return;
            if (stage != 3) error = "blocked callback order";
            stage = 4; ready.countDown();
        }
        void await() throws Exception {
            if (!ready.await(5, TimeUnit.SECONDS) || error != null)
                throw new IllegalStateException(error == null ? "Network callback timeout" : error);
        }
    }

    static void run(Context context) {
        ConnectivityManager manager = context.getSystemService(ConnectivityManager.class);
        Check defaults = new Check(), listen = new Check();
        boolean registeredDefault = false, registeredListen = false, registeredTimeout = false;
        ConnectivityManager.NetworkCallback unavailable = null;
        HandlerThread thread = new HandlerThread("connectivity-check-callback"); thread.start();
        Handler handler = new Handler(thread.getLooper());
        try {
            manager.registerDefaultNetworkCallback(defaults, handler); registeredDefault = true; defaults.await();
            Network network = manager.getActiveNetwork();
            NetworkCapabilities caps = manager.getNetworkCapabilities(network);
            LinkProperties links = manager.getLinkProperties(network);
            if (network == null || caps == null || links == null || manager.getAllNetworks().length != 1 ||
                    !caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET) || links.getDnsServers().isEmpty())
                throw new IllegalStateException("Host-default projection missing");
            manager.registerNetworkCallback(new NetworkRequest.Builder()
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET).build(), listen, handler);
            registeredListen = true; listen.await();
            CountDownLatch timeout = new CountDownLatch(1);
            unavailable = new ConnectivityManager.NetworkCallback() {
                @Override public void onUnavailable() { timeout.countDown(); }
            };
            int transport = caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) ?
                    NetworkCapabilities.TRANSPORT_WIFI_AWARE : NetworkCapabilities.TRANSPORT_ETHERNET;
            manager.requestNetwork(new NetworkRequest.Builder().addTransportType(transport).build(),
                    unavailable, handler, 700); registeredTimeout = true;
            if (!timeout.await(3, TimeUnit.SECONDS)) throw new IllegalStateException("Unmatched request did not expire");
            IBinder binder = (IBinder) Class.forName("android.os.ServiceManager")
                    .getMethod("checkService", String.class).invoke(null, "connectivity");
            // Fixed public QPR3 Stub transaction IDs, also checked by the packer.
            denied(binder, 2, p -> { p.writeInt(1000); p.writeInt(0); }, false);
            denied(binder, 19, p -> {}, false);
            denied(binder, 36, p -> p.writeInt(0), false);
            denied(binder, 31, p -> p.writeInt(0), false);
            denied(binder, 16, p -> { p.writeInt(1); network.writeToParcel(p, 0);
                p.writeString("not.the.callers.package"); p.writeString(null); }, false);
            denied(binder, 47, p -> p.writeInt(0), true);
            Log.i("ContainerHome", "connectivity default+listen=2 ordered=4 timeout=1 unauthorized=5 malformed=1 passed");
            if (new File("/data/check-network-recovery").isFile()) recovery(manager, handler);
        } catch (Exception e) { Log.e("ContainerHome", "connectivity check failed", e); }
        finally {
            if (registeredDefault) manager.unregisterNetworkCallback(defaults);
            if (registeredListen) manager.unregisterNetworkCallback(listen);
            if (registeredTimeout) manager.unregisterNetworkCallback(unavailable);
            thread.quitSafely();
        }
    }

    private static void recovery(ConnectivityManager manager, Handler handler) throws Exception {
        CountDownLatch armed = new CountDownLatch(1), lost = new CountDownLatch(1), restored = new CountDownLatch(1);
        ConnectivityManager.NetworkCallback monitor = new ConnectivityManager.NetworkCallback() {
            boolean failed, returning;
            @Override public void onAvailable(Network network) {
                returning = failed; armed.countDown();
            }
            @Override public void onLost(Network network) {
                failed = true; Log.i("ContainerHome", "connectivity stale snapshot lost"); lost.countDown();
            }
            @Override public void onBlockedStatusChanged(Network network, boolean blocked) {
                if (returning) { Log.i("ContainerHome", "connectivity snapshot recovered"); restored.countDown(); }
            }
        };
        manager.registerDefaultNetworkCallback(monitor, handler);
        try {
            if (!armed.await(3, TimeUnit.SECONDS)) throw new IllegalStateException("Recovery monitor unavailable");
            Log.i("ContainerHome", "connectivity recovery armed");
            if (!lost.await(15, TimeUnit.SECONDS) || !restored.await(8, TimeUnit.SECONDS))
                throw new IllegalStateException("Network snapshot recovery timeout");
            if (manager.getActiveNetwork() == null) throw new IllegalStateException("Network not restored");
        } finally { manager.unregisterNetworkCallback(monitor); }
    }
}
