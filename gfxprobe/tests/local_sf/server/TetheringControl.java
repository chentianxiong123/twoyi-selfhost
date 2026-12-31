// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.content.Context;
import android.content.pm.PackageManager;
import android.os.*;
import java.lang.reflect.Array;
import java.util.*;

/** Guest capability endpoint. Never starts a host radio, DHCP, NAT or offload.
 * All connector methods are oneway: permission failures use the public result
 * channels instead of exceptions that would leave callers waiting indefinitely.
 */
public final class TetheringControl {
    // Pinned QPR3 TetheringManager constants, not errno values.
    private static final int UNSUPPORTED = 3, INTERNAL = 5, ENTITLEMENT_UNKNOWN = 13;
    private static final int NO_CHANGE = 14, NO_ACCESS = 15, UNKNOWN_TYPE = 16;
    private final Context context;
    private final Map<IBinder, Watch> watches = new HashMap<>();

    public TetheringControl(Context context) {
        if (context == null || Binder.getCallingUid() != 1000)
            throw new SecurityException("Guest system context required");
        this.context = context;
        System.err.println("ContainerTethering: public-aidl=11 backend=absent host-controls=0 callbacks=bounded");
    }

    private boolean permission(String name) {
        return Binder.getCallingUid() == 1000 || context.checkCallingOrSelfPermission(name) == PackageManager.PERMISSION_GRANTED;
    }

    private boolean owner(Object pkg) {
        if (!(pkg instanceof String)) return false;
        String[] packages = context.getPackageManager().getPackagesForUid(Binder.getCallingUid());
        return packages != null && Arrays.asList(packages).contains(pkg);
    }

    private boolean access(Object pkg) {
        return owner(pkg) && (permission("android.permission.ACCESS_NETWORK_STATE") ||
                permission("android.permission.TETHER_PRIVILEGED"));
    }

    private boolean change(Object pkg) {
        // This profile does not implement WRITE_SETTINGS/AppOps delegation.
        return owner(pkg) && permission("android.permission.TETHER_PRIVILEGED");
    }

    private static IBinder binder(Object value) {
        return value instanceof IInterface ? ((IInterface)value).asBinder() : null;
    }

    private interface Payload { void write(Parcel data); }
    private static boolean send(IBinder target, String descriptor, int code, Payload payload) {
        if (target == null) return false;
        Parcel data = Parcel.obtain();
        try {
            data.writeInterfaceToken(descriptor); payload.write(data);
            return target.transact(code, data, null, IBinder.FLAG_ONEWAY);
        } catch (RemoteException | RuntimeException e) { return false; }
        finally { data.recycle(); }
    }

    private static void result(Object listener, int code) {
        send(binder(listener), "android.net.IIntResultListener", 1, p -> p.writeInt(code));
    }

    private static void stopped(IBinder target, int error) {
        send(target, "android.net.ITetheringEventCallback", 2, p -> p.writeInt(error));
    }

    private static Object create(String name) throws ReflectiveOperationException {
        return Class.forName("android.net." + name).getConstructor().newInstance();
    }

    private static void set(Object target, String name, Object value) throws ReflectiveOperationException {
        target.getClass().getField(name).set(target, value);
    }

    private static Parcelable initial() throws ReflectiveOperationException {
        Object config = create("TetheringConfigurationParcel");
        for (String field : new String[]{"defaultIPv4DNS", "legacyDhcpRanges", "provisioningApp",
                "tetherableBluetoothRegexs", "tetherableUsbRegexs", "tetherableWifiRegexs"})
            set(config, field, new String[0]);
        set(config, "preferredUpstreamIfaceTypes", new int[0]);
        set(config, "provisioningAppNoUi", "");
        set(config, "subId", -1);
        Object states = create("TetherStatesParcel");
        Class<?> iface = Class.forName("android.net.TetheringInterface");
        for (String field : new String[]{"availableList", "erroredIfaceList", "localOnlyList", "tetheredList"})
            set(states, field, Array.newInstance(iface, 0));
        set(states, "lastErrorList", new int[0]);
        Object event = create("TetheringCallbackStartedParcel");
        set(event, "config", config); set(event, "states", states);
        set(event, "supportedTypes", 0L); set(event, "upstreamNetwork", null);
        set(event, "offloadStatus", 0); set(event, "tetheredClients", Collections.emptyList());
        return (Parcelable)event;
    }

    private final class Watch implements IBinder.DeathRecipient {
        final IBinder token;
        final int uid = Binder.getCallingUid();
        Watch(IBinder token) { this.token = token; }
        @Override public void binderDied() {
            synchronized (TetheringControl.this) { remove(token); }
        }
    }

    private void remove(IBinder token) {
        Watch old = watches.remove(token);
        if (old != null) {
            try { token.unlinkToDeath(old, 0); }
            catch (NoSuchElementException alreadyDead) { }
        }
    }

    private void register(Object callback, Object pkg) {
        IBinder token = binder(callback);
        if (token == null) return;
        if (!access(pkg)) { stopped(token, NO_ACCESS); return; }
        Watch old = watches.get(token);
        if (old != null && old.uid != Binder.getCallingUid()) { stopped(token, NO_ACCESS); return; }
        long count = watches.values().stream().filter(w -> w.uid == Binder.getCallingUid()).count();
        if (old == null && (count >= 16 || watches.size() >= 128)) { stopped(token, INTERNAL); return; }
        try {
            Parcelable event = initial();
            if (old == null) {
                Watch watch = new Watch(token);
                token.linkToDeath(watch, 0); watches.put(token, watch);
                // Death may race registration; queued binderDied removes this entry.
            }
            if (!send(token, "android.net.ITetheringEventCallback", 1, p -> p.writeTypedObject(event, 0))) remove(token);
        } catch (ReflectiveOperationException | RemoteException e) {
            remove(token); stopped(token, INTERNAL);
            System.err.println("ContainerTethering: callback initialization failed " + e);
        }
    }

    private static int type(Object value) {
        int type = (Integer)value;
        return type >= 0 && type <= 6 ? UNSUPPORTED : UNKNOWN_TYPE;
    }

    public synchronized Object call(String method, Object[] a) {
        switch (method) {
            case "isTetheringSupported":
                result(a[2], access(a[0]) ? UNSUPPORTED : NO_ACCESS); break;
            case "registerTetheringEventCallback":
                register(a[0], a[1]); break;
            case "unregisterTetheringEventCallback": {
                IBinder token = binder(a[0]); Watch watch = watches.get(token);
                // An unauthorized caller must not invalidate another UID's token.
                if (owner(a[1]) && watch != null && watch.uid == Binder.getCallingUid()) remove(token);
                break;
            }
            case "requestLatestTetheringEntitlementResult":
                if (a[1] instanceof ResultReceiver) ((ResultReceiver)a[1]).send(!change(a[3]) ? NO_CHANGE :
                        type(a[0]) == UNKNOWN_TYPE ? UNKNOWN_TYPE : ENTITLEMENT_UNKNOWN, null);
                break;
            case "setPreferTestNetworks":
                result(a[1], permission("android.permission.MANAGE_TEST_NETWORKS") ? UNSUPPORTED : NO_CHANGE); break;
            case "startTethering":
                // No request is acted on, including entitlement exemptions.
                result(a[3], !change(a[1]) ? NO_CHANGE : a[0] == null ? INTERNAL : UNSUPPORTED); break;
            case "stopTethering":
                result(a[3], !change(a[1]) ? NO_CHANGE : type(a[0])); break;
            case "tether":
            case "untether":
            case "setUsbTethering":
                result(a[3], change(a[1]) ? UNSUPPORTED : NO_CHANGE); break;
            case "stopAllTethering":
                result(a[2], change(a[0]) ? UNSUPPORTED : NO_CHANGE); break;
            default:
                throw new IllegalArgumentException("Unknown public tethering method " + method);
        }
        return null;
    }
}
