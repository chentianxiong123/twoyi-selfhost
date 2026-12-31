// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.app.KeyguardManager;
import android.content.Context;
import android.os.IBinder;
import android.os.Parcel;
import android.util.Log;

/** Real ordinary-app Binder calls to the public LockSettingsService. */
final class LockCheck {
    private static final String DESCRIPTOR = "com.android.internal.widget.ILockSettings";
    private interface Payload { void write(Parcel data); }

    private static void call(IBinder service, int code, Payload payload, boolean denied) throws Exception {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken(DESCRIPTOR);
            payload.write(data);
            if (!service.transact(code, data, reply, 0)) throw new IllegalStateException("Unknown lock operation");
            try {
                reply.readException();
            } catch (SecurityException error) {
                if (denied) return;
                throw error;
            }
            if (denied || reply.dataAvail() != 4 || reply.readInt() != 0 || reply.dataAvail() != 0)
                throw new IllegalStateException("Unexpected lock capability/permission result");
        } finally { data.recycle(); reply.recycle(); }
    }

    static void run(Context context) {
        try {
            if (context.getPackageManager().hasSystemFeature("android.software.secure_lock_screen") ||
                    context.getSystemService(KeyguardManager.class).isDeviceSecure())
                throw new IllegalStateException("Guest incorrectly advertises secure credentials");
            IBinder service = (IBinder) Class.forName("android.os.ServiceManager")
                    .getMethod("checkService", String.class).invoke(null, "lock_settings");
            if (service == null || !DESCRIPTOR.equals(service.getInterfaceDescriptor()))
                throw new IllegalStateException("Missing public lock endpoint");
            // IDs and argument layouts checked against the pinned public QPR3 Stub.
            call(service, 44, p -> {}, false); // hasSecureLockScreen
            call(service, 1, p -> { p.writeString("container.lockcheck.never"); p.writeInt(1); p.writeInt(0); }, true);
            call(service, 2, p -> { p.writeString("container.lockcheck.never"); p.writeLong(1); p.writeInt(0); }, true);
            call(service, 3, p -> { p.writeString("container.lockcheck.never"); p.writeString("never"); p.writeInt(0); }, true);
            call(service, 7, p -> { p.writeInt(0); p.writeInt(0); p.writeInt(0); }, true);
            call(service, 8, p -> p.writeInt(0), true);
            call(service, 9, p -> { p.writeInt(0); p.writeInt(0); p.writeStrongBinder(null); }, true);
            call(service, 10, p -> { p.writeInt(0); p.writeInt(0); p.writeInt(0); }, true);
            call(service, 14, p -> p.writeInt(0), true);
            call(service, 15, p -> { p.writeInt(0); p.writeInt(0); }, true);
            Log.i("ContainerHome", "lock capabilities=3 unauthorized=9 passed");
        } catch (Exception error) { Log.e("ContainerHome", "lock profile check failed", error); }
    }
}
