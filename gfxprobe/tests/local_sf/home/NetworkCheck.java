// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.os.IBinder;
import android.os.Parcel;
import android.util.Log;

/** Isolated runner only: real app-to-SystemServer calls, no host controls. */
final class NetworkCheck {
    private interface Payload { void write(Parcel data); }

    private static void call(String serviceName, String descriptor, int code,
            Payload payload, int expected) throws Exception {
        IBinder service = (IBinder) Class.forName("android.os.ServiceManager")
                .getMethod("checkService", String.class).invoke(null, serviceName);
        if (service == null || !descriptor.equals(service.getInterfaceDescriptor()))
            throw new IllegalStateException("Missing network endpoint: " + serviceName);
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken(descriptor);
            payload.write(data);
            if (!service.transact(code, data, reply, 0)) throw new IllegalStateException("Unknown network operation");
            try {
                reply.readException();
            } catch (SecurityException denied) {
                if (expected == 1) return;
                throw denied;
            } catch (IllegalArgumentException invalid) {
                if (expected == 2) return;
                throw invalid;
            } catch (UnsupportedOperationException unsupported) {
                if (expected == 3) return;
                throw unsupported;
            }
            if (expected == 4 && reply.dataAvail() == 0) return;
            if (expected != 0 || reply.dataAvail() != 4 || reply.readInt() != 0 || reply.dataAvail() != 0)
                throw new IllegalStateException("Invalid network capability/permission result");
        } finally { data.recycle(); reply.recycle(); }
    }

    static void run() {
        try {
            String management = "android.os.INetworkManagementService", vpn = "android.net.IVpnManager";
            // IDs verified against the fixed public QPR3 Framework's AIDL Stub.
            call("network_management", management, 43, p -> {}, 0);
            call("vpn_management", vpn, 19, p -> {}, 0);
            call("vpn_management", vpn, 20, p -> {}, 0);
            call("network_management", management, 3, p -> {}, 1);
            call("network_management", management, 8, p -> p.writeString("container-test"), 1);
            call("network_management", management, 44, p -> p.writeInt(1), 1);
            call("vpn_management", vpn, 24, p -> p.writeInt(0), 1);
            call("vpn_management", vpn, 3, p -> p.writeInt(0), 1);
            call("network_management", management, 43, p -> p.writeInt(1), 2);
            int uid = android.os.Process.myUid();
            call("network_management", management, 42, p -> { p.writeInt(uid); p.writeInt(0); }, 4);
            call("network_management", management, 42, p -> { p.writeInt(uid); p.writeInt(2); }, 3);
            call("network_management", management, 42, p -> { p.writeInt(1000); p.writeInt(0); }, 1);
            Log.i("ContainerHome", "network controls capabilities=3 unauthorized=6 malformed=1 cleartext-default=1 unsupported=1 passed");
        } catch (Exception e) { Log.e("ContainerHome", "network controls check failed", e); }
    }
}
