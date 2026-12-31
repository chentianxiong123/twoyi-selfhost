// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.content.Context;
import android.content.Intent;
import android.net.*;
import android.os.*;
import io.androidcontainer.network.NetworkSnapshot;
import java.nio.file.Paths;
import java.util.*;

/** Default-network observation for the shared-UID APK profile. No guest routing backend.
 * The generated subclass of the public AIDL Stub handles the complete wire ABI.
 * Requests can observe/match the APK's default network, never activate another one.
 */
public final class ConnectivityControl {
    private final Context context;
    private final Handler handler;
    private NetworkSnapshot state;
    private final Map<Integer, Watch> watches = new HashMap<>();
    private int nextRequest = 1;
    private final Class<?> requestType;
    private final java.lang.reflect.Constructor<NetworkRequest> requestConstructor;

    public ConnectivityControl(Context context) throws ReflectiveOperationException {
        if (Binder.getCallingUid() != 1000 || context == null)
            throw new SecurityException("Guest system context required");
        this.context = context;
        requestType = Class.forName("android.net.NetworkRequest$Type");
        requestConstructor = NetworkRequest.class.getConstructor(
                NetworkCapabilities.class, int.class, int.class, requestType);
        HandlerThread thread = new HandlerThread("container-connectivity");
        thread.start(); handler = new Handler(thread.getLooper());
        handler.post(new Runnable() {
            @Override public void run() { poll(); handler.postDelayed(this, 500); }
        });
        System.err.println("ContainerConnectivity: public-aidl=85 source=host-default controls=0");
    }

    private void access() {
        context.enforceCallingOrSelfPermission("android.permission.ACCESS_NETWORK_STATE", "Guest network state");
    }

    private void admin() {
        if (Binder.getCallingUid() != 1000)
            context.enforceCallingOrSelfPermission("android.permission.NETWORK_SETTINGS", "Guest network administration");
    }

    private void ownUid(int uid) {
        if (uid != Binder.getCallingUid() && Binder.getCallingUid() != 1000)
            throw new SecurityException("Cannot query another guest UID");
    }

    private void packageName(String name) {
        if (Binder.getCallingUid() == 1000 && name == null) return;
        String[] names = context.getPackageManager().getPackagesForUid(Binder.getCallingUid());
        if (names == null || !Arrays.asList(names).contains(name))
            throw new SecurityException("Package does not belong to calling guest UID");
    }

    private Network network() { return state == null ? null : state.network; }
    private boolean isNetwork(Object n) { return network() != null && network().equals(n); }
    private boolean online() { return network() != null; }
    private NetworkCapabilities capabilities() {
        return online() ? new NetworkCapabilities(state.caps) : null;
    }

    private LinkProperties links() throws ReflectiveOperationException {
        return online() ? LinkProperties.class.getConstructor(LinkProperties.class).newInstance(state.links) : null;
    }

    private int legacyType() {
        if (!online()) return -1;
        if (state.caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) return ConnectivityManager.TYPE_VPN;
        if (state.caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) return ConnectivityManager.TYPE_WIFI;
        if (state.caps.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR)) return ConnectivityManager.TYPE_MOBILE;
        if (state.caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)) return ConnectivityManager.TYPE_ETHERNET;
        if (state.caps.hasTransport(NetworkCapabilities.TRANSPORT_BLUETOOTH)) return ConnectivityManager.TYPE_BLUETOOTH;
        return 8; // legacy TYPE_DUMMY is hidden from the SDK.
    }

    private NetworkInfo info() throws ReflectiveOperationException {
        if (!online()) return null;
        int type = legacyType();
        String label = type == 1 ? "WIFI" : type == 0 ? "MOBILE" : type == 17 ? "VPN" : "HOST";
        NetworkInfo info = new NetworkInfo(type, 0, label, "");
        NetworkInfo.class.getMethod("setIsAvailable", boolean.class).invoke(info, true);
        NetworkInfo.class.getMethod("setRoaming", boolean.class).invoke(info,
                !state.caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_ROAMING));
        info.setDetailedState(state.blocked ? NetworkInfo.DetailedState.BLOCKED :
                NetworkInfo.DetailedState.CONNECTED, null, null);
        return info;
    }

    private NetworkRequest request(NetworkCapabilities caps, int legacy, int id, String type)
            throws ReflectiveOperationException {
        Object value = requestType.getField(type).get(null);
        return requestConstructor.newInstance(caps, legacy, id, value);
    }

    private final class Watch implements IBinder.DeathRecipient {
        final int id, uid;
        final NetworkRequest request;
        final Messenger messenger;
        final IBinder token;
        Network delivered;
        NetworkCapabilities deliveredCaps;
        LinkProperties deliveredLinks;
        boolean deliveredBlocked;
        boolean everAvailable;
        Runnable timeout;
        Watch(int id, NetworkRequest request, Messenger messenger, IBinder token) {
            this.id = id; this.uid = Binder.getCallingUid(); this.request = request;
            this.messenger = messenger; this.token = token;
        }
        @Override public void binderDied() {
            synchronized (ConnectivityControl.this) { remove(id); }
        }
        boolean send(int what) throws ReflectiveOperationException {
            Message message = Message.obtain(); message.what = what;
            message.arg1 = state != null && state.blocked ? 1 : 0;
            Bundle bundle = new Bundle(); bundle.putParcelable("NetworkRequest", request);
            bundle.putParcelable("Network", what == 4 ? delivered : network());
            if (what == 2 || what == 6) bundle.putParcelable("NetworkCapabilities", capabilities());
            if (what == 2 || what == 7) bundle.putParcelable("LinkProperties", links());
            message.setData(bundle);
            try { messenger.send(message); return true; }
            catch (RemoteException e) { remove(id); return false; }
        }
        void update() throws ReflectiveOperationException {
            boolean matches = online() && request.canBeSatisfiedBy(state.caps);
            if (delivered != null && (!matches || !delivered.equals(network()))) {
                if (!send(4)) return; delivered = null;
            }
            if (!matches) return;
            if (delivered == null) {
                if (!send(2)) return; // Public CallbackHandler expands this to ordered available/caps/LP/blocked.
                everAvailable = true;
                if (timeout != null) { handler.removeCallbacks(timeout); timeout = null; }
            } else {
                if (!Objects.equals(deliveredCaps, state.caps) && !send(6)) return;
                if (!Objects.equals(deliveredLinks, state.links) && !send(7)) return;
                if (deliveredBlocked != state.blocked && !send(11)) return;
            }
            delivered = network(); deliveredCaps = capabilities(); deliveredLinks = links();
            deliveredBlocked = state.blocked;
        }
    }

    private void remove(int id) {
        Watch old = watches.remove(id);
        if (old != null) {
            if (old.timeout != null) { handler.removeCallbacks(old.timeout); old.timeout = null; }
            try { old.token.unlinkToDeath(old, 0); }
            catch (NoSuchElementException alreadyDead) { }
        }
    }

    private NetworkRequest watch(NetworkCapabilities caps, int legacy, String type,
            Messenger messenger, IBinder token, int timeout) throws Exception {
        if (caps == null || messenger == null || token == null || timeout < 0 || timeout > 86400000)
            throw new IllegalArgumentException("Invalid network request");
        long count = watches.values().stream().filter(w -> w.uid == Binder.getCallingUid()).count();
        if (count >= 100 || watches.size() >= 256) throw new IllegalStateException("Network callback limit");
        int id = nextRequest++;
        if (id <= 0) throw new IllegalStateException("Network request IDs exhausted");
        NetworkRequest request = request(new NetworkCapabilities(caps), legacy, id, type);
        Watch watch = new Watch(id, request, messenger, token);
        token.linkToDeath(watch, 0); watches.put(id, watch);
        handler.post(() -> {
            synchronized (ConnectivityControl.this) {
                if (watches.get(id) != watch) return;
                try { watch.update(); } catch (Exception e) { remove(id); }
            }
        });
        if (timeout != 0) {
            watch.timeout = () -> {
                synchronized (ConnectivityControl.this) {
                    if (watches.get(id) != watch || watch.everAvailable) return;
                    try { watch.send(5); } catch (Exception ignored) { }
                    remove(id);
                }
            };
            handler.postDelayed(watch.timeout, timeout);
        }
        return request;
    }

    private synchronized void poll() {
        NetworkSnapshot next = null;
        try { next = NetworkSnapshot.read(Paths.get("/data/host-network")); }
        catch (Exception unavailable) { /* Missing, invalid or expired heartbeat means offline. */ }
        if (next != null && state != null && next.serial == state.serial && next.timestamp == state.timestamp) return;
        Network previous = network();
        boolean changed = !Objects.equals(previous, next == null ? null : next.network);
        state = next;
        for (Watch watch : new ArrayList<>(watches.values())) {
            try { watch.update(); }
            catch (Exception e) { remove(watch.id); System.err.println("ContainerConnectivity: callback failed " + e); }
        }
        if (changed) {
            System.err.println("ContainerConnectivity: default=" + (online() ? "available" : "lost") +
                    " validated=" + (online() && state.caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)));
            try {
                Intent intent = new Intent(ConnectivityManager.CONNECTIVITY_ACTION);
                intent.addFlags(0x04000000); // FLAG_RECEIVER_REGISTERED_ONLY_BEFORE_BOOT
                intent.putExtra(ConnectivityManager.EXTRA_NO_CONNECTIVITY, !online());
                intent.putExtra(ConnectivityManager.EXTRA_NETWORK_INFO, info());
                Context.class.getMethod("sendBroadcastAsUser", Intent.class, UserHandle.class)
                        .invoke(context, intent, UserHandle.getUserHandleForUid(0));
            } catch (Exception e) { System.err.println("ContainerConnectivity: legacy broadcast unavailable " + e); }
        }
    }

    /** Called only by the generated typed public-ABI adapter. */
    public synchronized Object call(String method, Object[] a) {
        try { return dispatch(method, a); }
        catch (RuntimeException e) { throw e; }
        catch (Exception e) { throw new IllegalStateException("Connectivity operation failed: " + method, e); }
    }

    private Object dispatch(String method, Object[] a) throws Exception {
        // ActivityThread initializes the default proxy for every process,
        // including apps without ACCESS_NETWORK_STATE. Match that public ABI.
        if (method.equals("getGlobalProxy")) return null;
        if (method.equals("getProxyForNetwork"))
            return online() && (a[0] == null || isNetwork(a[0])) ? state.links.getHttpProxy() : null;
        if (method.equals("isDefaultNetworkActive")) return false; // No packet-activity backend.
        access();
        switch (method) {
            case "getActiveNetwork": return network();
            case "getActiveNetworkInfo": return info();
            case "getActiveLinkProperties": return links();
            case "getActiveNetworkForUid": ownUid((Integer)a[0]); return network();
            case "getActiveNetworkInfoForUid": ownUid((Integer)a[0]); return info();
            case "getNetworkInfoForUid": ownUid((Integer)a[1]); return isNetwork(a[0]) ? info() : null;
            case "getAllNetworks": return online() ? new Network[]{network()} : new Network[0];
            case "getAllNetworkInfo": return online() ? new NetworkInfo[]{info()} : new NetworkInfo[0];
            case "getNetworkForType": return (Integer)a[0] == legacyType() ? network() : null;
            case "getNetworkInfo": return (Integer)a[0] == legacyType() ? info() : null;
            case "getLinkPropertiesForType": return (Integer)a[0] == legacyType() ? links() : null;
            case "getLinkProperties": return isNetwork(a[0]) ? links() : null;
            case "getNetworkCapabilities":
                packageName((String)a[1]); return isNetwork(a[0]) ? capabilities() : null;
            case "getDefaultNetworkCapabilitiesForUser":
                if ((Integer)a[0] != 0) throw new SecurityException("Only guest user0 exists");
                packageName((String)a[1]);
                return online() ? new NetworkCapabilities[]{capabilities()} : new NetworkCapabilities[0];
            case "isActiveNetworkMetered":
                return !online() || !state.caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED);
            case "isNetworkSupported": return online() && (Integer)a[0] == legacyType();
            case "getMultipathPreference": return 0; // This profile cannot request additional networks.
            case "getRestrictBackgroundStatusByCaller": return 1; // Guest policy installs no restrictions.
            case "getNetworkWatchlistConfigHash": return null;
            case "requestBandwidthUpdate": return false; // Host observation, no modem/Wi-Fi control.
            case "listenForNetwork":
                packageName((String)a[4]);
                if (((Integer)a[3] & ~1) != 0) throw new IllegalArgumentException("Network callback flags");
                return watch((NetworkCapabilities)a[0], -1, "LISTEN", (Messenger)a[1], (IBinder)a[2], 0);
            case "requestNetwork": {
                int uid = (Integer)a[0]; if (uid != -1) ownUid(uid);
                packageName((String)a[8]);
                if (((Integer)a[7] & ~1) != 0) throw new IllegalArgumentException("Network callback flags");
                Object[] types = requestType.getEnumConstants(); int index = (Integer)a[2];
                if (index < 0 || index >= types.length) throw new IllegalArgumentException("Network request type");
                String type = ((Enum<?>)types[index]).name();
                NetworkCapabilities caps = (NetworkCapabilities)a[1];
                if (type.equals("TRACK_SYSTEM_DEFAULT")) admin();
                else if (!type.equals("TRACK_DEFAULT") && !type.equals("REQUEST") &&
                        !type.equals("LISTEN_FOR_BEST") && !type.equals("BACKGROUND_REQUEST"))
                    throw new IllegalArgumentException("Unsupported network request type");
                if (type.equals("REQUEST") || type.equals("BACKGROUND_REQUEST"))
                    context.enforceCallingOrSelfPermission("android.permission.CHANGE_NETWORK_STATE", "Request guest network");
                if (type.equals("TRACK_DEFAULT") || type.equals("TRACK_SYSTEM_DEFAULT"))
                    caps = NetworkSnapshot.emptyCapabilities();
                return watch(caps, (Integer)a[6], type, (Messenger)a[3], (IBinder)a[5], (Integer)a[4]);
            }
            case "releaseNetworkRequest": {
                if (a[0] == null) throw new IllegalArgumentException("Missing network request");
                int id = NetworkRequest.class.getField("requestId").getInt(a[0]);
                Watch watch = watches.get(id);
                if (watch != null) { ownUid(watch.uid); remove(id); }
                return null;
            }
            case "reportNetworkConnectivity":
                context.enforceCallingOrSelfPermission("android.permission.CHANGE_NETWORK_STATE", "Network report");
                return null; // Advisory only; cannot change the host's validation verdict.
            case "systemReady": admin(); return null;
            case "getDefaultRequest":
                admin(); return request((NetworkCapabilities)NetworkRequest.class.getField("networkCapabilities")
                        .get(new NetworkRequest.Builder().addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                            .build()), -1, 0, "REQUEST");
            case "getRedactedLinkPropertiesForPackage":
                admin(); return null; // No privileged host details are ever retained.
            case "getRedactedNetworkCapabilitiesForPackage":
                admin(); return a[0] == null ? null : new NetworkCapabilities((NetworkCapabilities)a[0]);
            case "getTetherableIfaces": case "getTetheredIfaces": case "getTetheringErroredIfaces":
            case "getTetherableUsbRegexs": case "getTetherableWifiRegexs":
                return new String[0];
            default:
                admin();
                throw new UnsupportedOperationException("Host-default observation only: " + method);
        }
    }
}
