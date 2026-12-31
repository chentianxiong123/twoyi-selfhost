// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.content.Context;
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

/** Guest-owned network controls only. Sockets still use the host APK's network.
 * No netd, host interface configuration, firewall, tethering or VPN backend.
 * The platform AIDL defines the wire ABI; unimplemented actions fail explicitly.
 */
public final class NetworkControl extends Binder {
    private final Context context;
    private final boolean vpn;
    private final String descriptor;
    private final Map<Integer, String> methods = new HashMap<>();
    private final RemoteCallbackList<IInterface> observers = new RemoteCallbackList<>();

    private NetworkControl(Context context, boolean vpn) throws ReflectiveOperationException {
        if (Binder.getCallingUid() != 1000 || context == null)
            throw new SecurityException("Guest system context required");
        this.context = context;
        this.vpn = vpn;
        descriptor = vpn ? "android.net.IVpnManager" : "android.os.INetworkManagementService";
        attachInterface(null, descriptor);
        // Resolve the public QPR3 transaction IDs rather than duplicating an
        // interface declaration or inheriting an image-specific service class.
        for (Field field : Class.forName(descriptor + "$Stub").getDeclaredFields()) {
            if (!field.getName().startsWith("TRANSACTION_") || field.getType() != int.class ||
                    !Modifier.isStatic(field.getModifiers())) continue;
            field.setAccessible(true);
            int code = field.getInt(null);
            if (code < FIRST_CALL_TRANSACTION || code > LAST_CALL_TRANSACTION ||
                    methods.put(code, field.getName().substring(12)) != null)
                throw new IllegalStateException("Invalid network AIDL transaction");
        }
        if (methods.size() != (vpn ? 25 : 55))
            throw new IllegalStateException("Unexpected network AIDL method count: " + methods.size());
        System.err.println("ContainerNetwork: " + (vpn ? "vpn" : "management") +
                " backend=absent host-controls=0 methods=" + methods.size());
    }

    public static IBinder createManagement(Context context) throws ReflectiveOperationException {
        return new NetworkControl(context, false);
    }

    public static IBinder createVpn(Context context) throws ReflectiveOperationException {
        return new NetworkControl(context, true);
    }

    private static void complete(Parcel data) {
        if (data.dataAvail() != 0) throw new IllegalArgumentException("Unexpected network payload");
    }

    private void authorize() {
        if (vpn) context.enforceCallingOrSelfPermission("android.permission.CONTROL_VPN", "Guest VPN status");
        // This profile has no delegated network stack. Only guest system_server
        // may manage its observers or query its empty interface inventory.
        else if (Binder.getCallingUid() != 1000)
            throw new SecurityException("Guest system network identity required");
    }

    private static void user0(Parcel data) {
        if (data.dataAvail() != 4) throw new IllegalArgumentException("Invalid guest user payload");
        int user = data.readInt();
        if (user != 0 || Binder.getCallingUid() / 100000 != 0)
            throw new SecurityException("Only guest user0 network status is available");
        complete(data);
    }

    @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags)
            throws RemoteException {
        String method = methods.get(code);
        if (method == null) return super.onTransact(code, data, reply, flags);
        data.enforceInterface(descriptor);
        if (reply == null || (flags & FLAG_ONEWAY) != 0)
            throw new IllegalArgumentException("Network controls require a synchronous call");
        // These are process/capability questions, not administrative operations.
        if ((!vpn && "isBandwidthControlEnabled".equals(method)) ||
                (vpn && ("isCallerCurrentAlwaysOnVpnApp".equals(method) ||
                         "isCallerCurrentAlwaysOnVpnLockdownApp".equals(method)))) {
            complete(data);
            reply.writeNoException(); reply.writeInt(0); return true;
        }
        if (!vpn && "setUidCleartextNetworkPolicy".equals(method)) {
            // StrictMode initializes this for every app. Removing a rule is
            // idempotent here because this endpoint never installs one.
            if (data.dataAvail() != 8) throw new IllegalArgumentException("Invalid cleartext policy payload");
            int uid = data.readInt(), policy = data.readInt();
            if (uid < 0 || (uid != Binder.getCallingUid() && Binder.getCallingUid() != 1000))
                throw new SecurityException("Cannot change another guest UID's cleartext policy");
            if (policy < 0 || policy > 2) throw new IllegalArgumentException("Invalid cleartext policy");
            if (policy != 0)
                throw new UnsupportedOperationException("Guest netd cleartext enforcement unavailable");
            reply.writeNoException(); return true;
        }
        authorize();
        if (vpn) {
            switch (method) {
                case "getVpnConfig":
                case "getLegacyVpnInfo":
                    user0(data);
                    reply.writeNoException(); reply.writeInt(0); return true; // null typed object
                case "getAlwaysOnVpnPackage":
                    user0(data);
                    reply.writeNoException(); reply.writeString(null); return true;
                case "isVpnLockdownEnabled":
                    user0(data);
                    reply.writeNoException(); reply.writeInt(0); return true;
                case "getVpnLockdownAllowlist":
                    user0(data);
                    reply.writeNoException(); reply.writeStringList(java.util.Collections.emptyList()); return true;
                default: break;
            }
        } else {
            switch (method) {
                case "registerObserver":
                case "unregisterObserver": {
                    IBinder binder = data.readStrongBinder();
                    complete(data);
                    if (binder == null) throw new IllegalArgumentException("Missing network observer");
                    // Only binder identity and death tracking are needed: there
                    // are no guest-managed interfaces whose events we can send.
                    IInterface observer = () -> binder;
                    synchronized (observers) {
                        if ("registerObserver".equals(method)) {
                            if (observers.getRegisteredCallbackCount() >= 32)
                                throw new IllegalStateException("Network observer limit");
                            if (!observers.register(observer))
                                throw new IllegalStateException("Dead network observer");
                        } else observers.unregister(observer);
                    }
                    reply.writeNoException(); return true;
                }
                case "listInterfaces":
                case "listTetheredInterfaces":
                case "getDnsForwarders":
                    complete(data);
                    reply.writeNoException(); reply.writeStringArray(new String[0]); return true;
                case "getIpForwardingEnabled":
                case "isTetheringStarted":
                case "isFirewallEnabled":
                    complete(data);
                    // Refers only to guest-owned controls, never host policy.
                    reply.writeNoException(); reply.writeInt(0); return true;
                default: break;
            }
        }
        throw new UnsupportedOperationException("Guest has no " + (vpn ? "VPN" : "netd") +
                " backend: " + method);
    }
}
