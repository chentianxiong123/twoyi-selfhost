// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.util.Log;

/** Cross-process checks against the public QPR3 policy Binder ABI. */
final class PolicyCheck {
    private static final String TOKEN = "android.net.INetworkPolicyManager";
    private interface Payload { void write(Parcel data); }

    private static void call(IBinder service, int code, Payload payload, int expected) throws Exception {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken(TOKEN); payload.write(data);
            if (!service.transact(code, data, reply, 0)) throw new IllegalStateException("Unknown policy transaction");
            try { reply.readException(); }
            catch (SecurityException denied) { if (expected == -1) return; throw denied; }
            catch (IllegalArgumentException invalid) { if (expected == -2) return; throw invalid; }
            if (expected < 0 || reply.dataAvail() != 4 || reply.readInt() != expected || reply.dataAvail() != 0)
                throw new IllegalStateException("Unexpected policy response: " + code);
        } finally { data.recycle(); reply.recycle(); }
    }

    static void run() {
        try {
            IBinder service = (IBinder) Class.forName("android.os.ServiceManager")
                    .getMethod("checkService", String.class).invoke(null, "netpolicy");
            if (service == null || !TOKEN.equals(service.getInterfaceDescriptor()))
                throw new IllegalStateException("Missing guest policy service");
            int uid = android.os.Process.myUid();
            call(service, 13, p -> {}, 1); // RESTRICT_BACKGROUND_STATUS_DISABLED
            call(service, 4, p -> p.writeInt(uid), -1);
            call(service, 1, p -> { p.writeInt(uid); p.writeInt(1); }, -1);
            call(service, 11, p -> p.writeInt(1), -1);
            call(service, 12, p -> {}, -1);
            call(service, 25, p -> { p.writeInt(uid); p.writeInt(0); }, -1);
            call(service, 26, p -> p.writeInt(uid), -1);
            call(service, 14, p -> p.writeInt(uid), -1);
            call(service, 6, p -> p.writeStrongBinder(new Binder()), -1);
            call(service, 9, p -> p.writeString("io.androidcontainer.home"), -1);
            call(service, 22, p -> p.writeInt(0), -1);
            call(service, 21, p -> { p.writeInt(0); p.writeInt(0); p.writeLong(0);
                p.writeString("io.androidcontainer.home"); }, -1);
            call(service, 13, p -> p.writeInt(99), -2);
            Log.i("ContainerHome", "network policy own-status=1 unauthorized=11 malformed=1 passed");
        } catch (Exception e) { Log.e("ContainerHome", "network policy check failed", e); }
    }
}
