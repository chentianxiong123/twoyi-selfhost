// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.content.Context;
import android.content.pm.PackageManager;
import android.net.Network;
import android.os.Binder;
import android.os.IBinder;
import android.os.IInterface;
import android.os.Parcel;
import android.os.RemoteCallbackList;
import android.os.RemoteException;
import java.lang.reflect.Field;
import java.lang.reflect.Modifier;
import java.util.HashMap;
import java.util.Map;
import java.util.Set;

/** Guest policy inventory. No netd rules, quotas or host policy are controlled. */
public final class PolicyControl extends Binder {
    private static final String DESCRIPTOR = "android.net.INetworkPolicyManager";
    private static final String MANAGE = "android.permission.MANAGE_NETWORK_POLICY";
    private final Context context;
    private final Map<Integer, String> methods = new HashMap<>();
    private final RemoteCallbackList<IInterface> listeners = new RemoteCallbackList<>();
    private static final Set<String> notices = new java.util.HashSet<>();

    private PolicyControl(Context context) throws ReflectiveOperationException {
        if (Binder.getCallingUid() != 1000 || context == null)
            throw new SecurityException("Guest system context required");
        this.context = context;
        attachInterface(null, DESCRIPTOR);
        for (Field field : Class.forName(DESCRIPTOR + "$Stub").getDeclaredFields()) {
            if (!field.getName().startsWith("TRANSACTION_") || field.getType() != int.class ||
                    !Modifier.isStatic(field.getModifiers())) continue;
            field.setAccessible(true);
            int code = field.getInt(null);
            if (code < FIRST_CALL_TRANSACTION || code > LAST_CALL_TRANSACTION ||
                    methods.put(code, field.getName().substring(12)) != null)
                throw new IllegalStateException("Invalid policy AIDL transaction");
        }
        if (methods.size() != 26) throw new IllegalStateException("Unexpected policy AIDL");
    }

    public static IBinder create(Context context) throws ReflectiveOperationException {
        PolicyControl service = new PolicyControl(context);
        Class<?> registry = Class.forName("com.android.server.LocalServices");
        Class<?> type = Class.forName("com.android.server.net.NetworkPolicyManagerInternal");
        if (registry.getMethod("getService", Class.class).invoke(null, type) != null)
            throw new IllegalStateException("Guest policy local service already registered");
        Object local = Class.forName("io.androidcontainer.server.PolicyLocal").getConstructor().newInstance();
        registry.getMethod("addService", Class.class, Object.class).invoke(null, type, local);
        System.err.println("ContainerPolicy: guest-only rules=0 enforcement=0 methods=26 local=9");
        return service;
    }

    private void permission(String name) {
        context.enforceCallingOrSelfPermission("android.permission." + name, "Guest network policy");
    }

    private void any(String first, String second) {
        if (context.checkCallingOrSelfPermission("android.permission." + first) != PackageManager.PERMISSION_GRANTED &&
                context.checkCallingOrSelfPermission("android.permission." + second) != PackageManager.PERMISSION_GRANTED)
            throw new SecurityException("Guest network policy requires " + first + " or " + second);
    }

    private static void complete(Parcel data) {
        if (data.dataAvail() != 0) throw new IllegalArgumentException("Unexpected policy payload");
    }

    private static int uid(Parcel data) {
        int uid = data.readInt();
        if (uid < 0 || uid >= 100000) throw new IllegalArgumentException("Only guest user0 UIDs supported");
        return uid;
    }

    private static boolean bool(Parcel data) {
        int value = data.readInt();
        if (value != 0 && value != 1) throw new IllegalArgumentException("Invalid policy boolean");
        return value != 0;
    }

    private static boolean number(Parcel data, Parcel reply, int value) {
        complete(data); reply.writeNoException(); reply.writeInt(value); return true;
    }

    @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags)
            throws RemoteException {
        String method = methods.get(code);
        if (method == null) return super.onTransact(code, data, reply, flags);
        data.enforceInterface(DESCRIPTOR);
        if (reply == null || (flags & FLAG_ONEWAY) != 0)
            throw new IllegalArgumentException("Policy requires a synchronous call");
        switch (method) {
            case "getRestrictBackgroundByCaller":
                permission("ACCESS_NETWORK_STATE");
                return number(data, reply, 1); // DISABLED: this guest installs no rules.
            case "getRestrictBackgroundStatus":
                any("NETWORK_STACK", "MAINLINE_NETWORK_STACK");
                uid(data); return number(data, reply, 1);
            case "getMultipathPreference":
                any("NETWORK_STACK", "MAINLINE_NETWORK_STACK");
                data.readTypedObject(Network.CREATOR); return number(data, reply, 0);
            case "isUidNetworkingBlocked":
                permission("OBSERVE_NETWORK_POLICY");
                uid(data); bool(data); return number(data, reply, 0);
            case "isUidRestrictedOnMeteredNetworks":
                permission("OBSERVE_NETWORK_POLICY");
                uid(data); return number(data, reply, 0);
            case "registerListener":
            case "unregisterListener": {
                any("CONNECTIVITY_INTERNAL", "OBSERVE_NETWORK_POLICY");
                IBinder binder = data.readStrongBinder();
                complete(data);
                if (binder == null) throw new IllegalArgumentException("Missing policy listener");
                IInterface listener = () -> binder;
                synchronized (listeners) {
                    if ("registerListener".equals(method)) {
                        // Replace an existing death registration first, so a
                        // duplicate remains valid at capacity. Do not iterate
                        // the mutable callback array while a peer can die.
                        listeners.unregister(listener);
                        if (listeners.getRegisteredCallbackCount() >= 32)
                            throw new IllegalStateException("Policy listener limit");
                        if (!listeners.register(listener)) throw new IllegalStateException("Dead policy listener");
                    } else listeners.unregister(listener);
                }
                reply.writeNoException(); return true;
            }
            case "getSubscriptionPlan":
            case "notifyStatsProviderWarningOrLimitReached":
                permission("MAINLINE_NETWORK_STACK");
                throw new UnsupportedOperationException("Guest has no subscription or stats quota backend");
            case "getSubscriptionPlansOwner":
                if (Binder.getCallingUid() != 1000) throw new SecurityException("Guest system identity required");
                data.readInt(); complete(data);
                reply.writeNoException(); reply.writeString(null); return true;
            case "getSubscriptionPlans":
            case "setSubscriptionPlans":
            case "setSubscriptionOverride":
                // No carrier delegation or guest subscriptions in this profile.
                permission("MANAGE_SUBSCRIPTION_PLANS");
                throw new UnsupportedOperationException("Guest subscriptions unavailable");
            default: break;
        }
        context.enforceCallingOrSelfPermission(MANAGE, "Guest network policy");
        switch (method) {
            case "getUidPolicy":
                uid(data); return number(data, reply, 0);
            case "getUidsWithPolicy":
                data.readInt(); complete(data);
                reply.writeNoException(); reply.writeIntArray(new int[0]); return true;
            case "getRestrictBackground": return number(data, reply, 0);
            case "getNetworkPolicies":
                // More restrictive than the phone-state app-op fallback: no
                // subscription identity is exposed by this guest profile.
                permission("READ_PRIVILEGED_PHONE_STATE");
                data.readString(); complete(data);
                reply.writeNoException(); reply.writeInt(0); return true; // empty typed array
            default:
                throw new UnsupportedOperationException("Guest netd policy enforcement unavailable: " + method);
        }
    }

    private static void internal() {
        // LocalServices calls can arrive while the thread retains a Binder
        // caller identity. This API is never published as a Binder endpoint.
        if (android.os.Process.myUid() != 1000) throw new SecurityException("Guest system process required");
    }

    private static void advisory(String name) {
        internal();
        synchronized (notices) {
            if (notices.add(name)) System.err.println("ContainerPolicy: advisory=" + name + " enforcement=0");
        }
    }

    public static long getSubscriptionOpportunisticQuota(Network network, int quotaType) {
        internal(); return -1L; // UNKNOWN, never invent an unlimited mobile quota.
    }
    public static void onAdminDataAvailable() { advisory("admin-ready"); }
    public static void onTempPowerSaveWhitelistChange(int appId, boolean added, int reason, String text) {
        if (appId < 0 || appId >= 100000) throw new IllegalArgumentException("Invalid guest app id");
        advisory("temporary-power-allowlist");
    }
    public static void resetUserState(int user) {
        internal();
        if (user != 0) throw new UnsupportedOperationException("Only guest user0 policy exists");
        advisory("reset-empty-user0");
    }
    public static void setAppIdleWhitelist(int uid, boolean allowed) {
        if (uid < 0 || uid >= 100000) throw new IllegalArgumentException("Invalid guest uid");
        advisory("idle-allowlist");
    }
    public static void setLowPowerStandbyActive(boolean active) {
        internal();
        if (active) throw new UnsupportedOperationException("Guest standby network enforcement unavailable");
        advisory("standby-inactive");
    }
    public static void setLowPowerStandbyAllowlist(int[] uids) {
        internal();
        if (uids == null || uids.length > 4096) throw new IllegalArgumentException("Invalid standby allowlist");
        for (int uid : uids) if (uid < 0 || uid >= 100000)
            throw new IllegalArgumentException("Invalid standby uid");
        advisory("standby-allowlist");
    }
    public static void setMeteredRestrictedPackages(Set<String> packages, int user) {
        internal();
        if (user != 0 || packages == null) throw new IllegalArgumentException("Invalid metered package request");
        if (!packages.isEmpty()) throw new UnsupportedOperationException("Guest metered enforcement unavailable");
        advisory("empty-metered-packages");
    }
    public static void setMeteredRestrictedPackagesAsync(Set<String> packages, int user) {
        setMeteredRestrictedPackages(packages, user);
    }
}
