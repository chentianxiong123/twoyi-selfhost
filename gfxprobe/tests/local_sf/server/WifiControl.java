// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.content.Context;
import android.content.pm.PackageManager;
import android.net.DhcpInfo;
import android.net.wifi.WifiInfo;
import android.net.wifi.WifiManager;
import android.os.*;
import java.util.*;

/** Guest-owned radio capability service. Networking is observed separately by
 * ConnectivityControl; this endpoint never opens a host radio or a HAL socket.
 * No successful control, scan, lock, configuration or energy sample is invented.
 */
public final class WifiControl {
    private final Context context;
    private final List<Watch> watches = new ArrayList<>();

    public WifiControl(Context context) {
        if (context == null || Binder.getCallingUid() != 1000)
            throw new SecurityException("Guest system context required");
        this.context = context;
        System.err.println("ContainerWifi: public-aidl=159 radio=absent host-controls=0 callbacks=bounded");
    }

    private boolean allowed(String permission) {
        return Binder.getCallingUid() == 1000 ||
                context.checkCallingOrSelfPermission("android.permission." + permission) == PackageManager.PERMISSION_GRANTED;
    }

    private void require(String permission) {
        if (!allowed(permission)) throw new SecurityException("Guest Wi-Fi requires " + permission);
    }

    private boolean owner(Object pkg) {
        if (pkg == null && Binder.getCallingUid() == 1000) return true;
        String[] names = context.getPackageManager().getPackagesForUid(Binder.getCallingUid());
        return pkg instanceof String && names != null && Arrays.asList(names).contains(pkg);
    }

    private void packageName(Object pkg) {
        if (!owner(pkg)) throw new SecurityException("Package does not belong to calling guest UID");
    }

    private void change(Object pkg) { packageName(pkg); require("CHANGE_WIFI_STATE"); }

    private static IBinder binder(Object value) {
        return value instanceof IInterface ? ((IInterface)value).asBinder() : null;
    }

    private interface Payload { void write(Parcel data); }
    private static boolean send(IBinder target, String name, int code, Payload payload) {
        if (target == null) return false;
        Parcel data = Parcel.obtain();
        try {
            data.writeInterfaceToken("android.net.wifi." + name); payload.write(data);
            return target.transact(code, data, null, IBinder.FLAG_ONEWAY);
        } catch (RemoteException | RuntimeException e) { return false; }
        finally { data.recycle(); }
    }

    private final class Watch implements IBinder.DeathRecipient {
        final String kind;
        final IBinder token;
        final int uid = Binder.getCallingUid();
        Watch(String kind, IBinder token) { this.kind = kind; this.token = token; }
        @Override public void binderDied() {
            synchronized (WifiControl.this) { remove(this); }
        }
    }

    private Watch find(String kind, IBinder token) {
        for (Watch watch : watches)
            if (watch.kind.equals(kind) && watch.token.equals(token)) return watch;
        return null;
    }

    private void remove(Watch watch) {
        if (!watches.remove(watch)) return;
        try { watch.token.unlinkToDeath(watch, 0); }
        catch (NoSuchElementException alreadyDead) { }
    }

    private void callback(String kind, Object value, boolean register) throws ReflectiveOperationException {
        IBinder token = binder(value);
        if (token == null) throw new IllegalArgumentException("Missing Wi-Fi callback");
        Watch watch = find(kind, token);
        if (watch != null && watch.uid != Binder.getCallingUid())
            throw new SecurityException("Callback belongs to another guest UID");
        if (!register) { if (watch != null) remove(watch); return; }
        if (watch == null) {
            long owned = watches.stream().filter(w -> w.uid == Binder.getCallingUid()).count();
            if (owned >= 16 || watches.size() >= 128) throw new IllegalStateException("Guest Wi-Fi callback limit");
            watch = new Watch(kind, token);
            try { token.linkToDeath(watch, 0); }
            catch (RemoteException dead) { return; }
            watches.add(watch);
        }
        boolean alive = true;
        switch (kind) {
            case "ITrafficStateCallback":
                alive = send(token, kind, 1, p -> p.writeInt(0)); break; // no guest radio activity
            case "IWifiVerboseLoggingStatusChangedListener":
                alive = send(token, kind, 1, p -> p.writeBoolean(false)); break;
            case "ISoftApCallback": {
                alive = send(token, kind, 1, p -> { p.writeInt(11); p.writeInt(0); }); // AP disabled
                alive &= send(token, kind, 2, p -> {
                    p.writeMap(Collections.emptyMap()); p.writeMap(Collections.emptyMap());
                    p.writeBoolean(false); p.writeBoolean(false);
                });
                Parcelable caps = (Parcelable)Class.forName("android.net.wifi.SoftApCapability")
                        .getConstructor(long.class).newInstance(0L);
                alive &= send(token, kind, 3, p -> p.writeTypedObject(caps, 0));
                break;
            }
            case "IScanResultsCallback":
                // Registration is passive. No scan completed and no event is generated.
                break;
            default: throw new IllegalArgumentException("Unknown Wi-Fi callback");
        }
        if (!alive) remove(watch);
    }

    private static Object emptyConfigurations() throws ReflectiveOperationException {
        return Class.forName("com.android.wifi.x.com.android.modules.utils.ParceledListSlice")
                .getConstructor(List.class).newInstance(Collections.emptyList());
    }

    public synchronized Object call(String method, Object[] a) {
        // All four public oneway calls must answer through their result Binder.
        // A synchronous exception would be swallowed and strand their clients.
        if (method.equals("getWifiActivityEnergyInfoAsync")) {
            send(binder(a[0]), "IOnWifiActivityEnergyInfoListener", 1, p -> p.writeInt(0));
            return null; // null sample: no hardware accounting backend, including unauthorized callers
        }
        if (method.equals("connect") || method.equals("save") || method.equals("forget")) {
            boolean authorized = allowed("NETWORK_SETTINGS");
            Object listener;
            if (method.equals("connect")) { listener = a[2]; authorized &= owner(a[3]); }
            else if (method.equals("save")) { listener = a[1]; authorized &= owner(a[2]); }
            else listener = a[1];
            int error = authorized ? 0 : 9; // public ERROR / NOT_AUTHORIZED
            send(binder(listener), "IActionListener", 2, p -> p.writeInt(error));
            return null;
        }
        require("ACCESS_WIFI_STATE");
        try { return dispatch(method, a); }
        catch (RuntimeException e) { throw e; }
        catch (ReflectiveOperationException e) { throw new IllegalStateException("Public Wi-Fi ABI mismatch: " + method, e); }
    }

    private Object dispatch(String method, Object[] a) throws ReflectiveOperationException {
        switch (method) {
            case "getSupportedFeatures": return 0L;
            case "getWifiEnabledState": return WifiManager.WIFI_STATE_DISABLED;
            case "getWifiApEnabledState": return 11; // WIFI_AP_STATE_DISABLED, fixed public QPR3 ABI
            case "getConnectionInfo":
                packageName(a[0]); return new WifiInfo.Builder().build();
            case "getCurrentNetwork": return null;
            case "getDhcpInfo": packageName(a[0]); return new DhcpInfo();
            case "getCountryCode": packageName(a[0]); return null;
            case "getConfiguredNetworks": packageName(a[0]); return emptyConfigurations();
            case "getNetworkSuggestions":
            case "getPasspointConfigurations":
                packageName(a[0]); return Collections.emptyList();
            case "getScanResults":
                packageName(a[0]); require("ACCESS_FINE_LOCATION"); return Collections.emptyList();
            case "getVerboseLoggingLevel": return 0;
            case "calculateSignalLevel": return WifiManager.calculateSignalLevel((Integer)a[0], 5);
            case "is24GHzBandSupported": case "is5GHzBandSupported": case "is6GHzBandSupported":
            case "is60GHzBandSupported": case "isWifiStandardSupported": case "isScanAlwaysAvailable":
            case "isAutoWakeupEnabled": case "isMulticastEnabled": case "isScanThrottleEnabled":
            case "isWifiPasspointEnabled": case "isDefaultCoexAlgorithmEnabled":
                return false;
            case "getStaConcurrencyForMultiInternetMode": return 0;
            case "setWifiEnabled": case "startScan": case "disconnect": case "reconnect": case "reassociate":
                change(a[0]); return false;
            case "enableNetwork": change(a[2]); return false;
            case "disableNetwork": case "removeNetwork":
                change(a[1]); return false;
            case "removeNonCallerConfiguredNetworks": change(a[0]); return false;
            case "addOrUpdateNetwork": change(a[1]); return -1;
            case "addOrUpdatePasspointConfiguration": case "removePasspointConfiguration":
                change(a[1]); return false;
            case "acquireWifiLock":
                require("WAKE_LOCK"); return false; // nothing acquired, never a pretend success
            case "releaseWifiLock": require("WAKE_LOCK"); return false;
            case "registerScanResultsCallback": case "unregisterScanResultsCallback":
                callback("IScanResultsCallback", a[0], method.startsWith("register")); return null;
            case "registerTrafficStateCallback": case "unregisterTrafficStateCallback":
                require("NETWORK_SETTINGS");
                callback("ITrafficStateCallback", a[0], method.startsWith("register")); return null;
            case "registerSoftApCallback": case "unregisterSoftApCallback":
                require("NETWORK_SETTINGS");
                callback("ISoftApCallback", a[0], method.startsWith("register")); return null;
            case "addWifiVerboseLoggingStatusChangedListener": case "removeWifiVerboseLoggingStatusChangedListener":
                callback("IWifiVerboseLoggingStatusChangedListener", a[0], method.startsWith("add")); return null;
            case "getFactoryMacAddresses":
                require("NETWORK_SETTINGS"); return new String[0];
            case "getWifiApConfiguration": case "getSoftApConfiguration":
                require("NETWORK_SETTINGS"); return null;
            default:
                // No undocumented delegation, no permissive default for unselected
                // controls, backups, vendor features, lock or location operations.
                require("NETWORK_SETTINGS");
                throw new UnsupportedOperationException("Guest Wi-Fi radio backend unavailable: " + method);
        }
    }
}
