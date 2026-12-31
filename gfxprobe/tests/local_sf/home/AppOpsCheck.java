// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.app.AppOpsManager;
import android.content.Context;
import android.os.IBinder;
import android.os.Parcel;
import android.os.Process;
import android.util.Log;

/** Ordinary guest app calling the public AppOps Binder; no host operations. */
final class AppOpsCheck {
    // QPR3 OP_POST_NOTIFICATION=11; its string constant is hidden from the SDK.
    private static final String OP = "android:post_notification";
    private interface Operation { void run() throws Exception; }
    private interface Payload { void write(Parcel data); }

    private static void denied(Operation operation) throws Exception {
        try { operation.run(); }
        catch (SecurityException expected) { return; }
        throw new IllegalStateException("Unauthorized AppOps operation succeeded");
    }

    private static void denied(IBinder service, int code, Payload payload) throws Exception {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken("com.android.internal.app.IAppOpsService");
            payload.write(data);
            if (!service.transact(code, data, reply, 0))
                throw new IllegalStateException("Unknown AppOps operation");
            denied(reply::readException);
        } finally { data.recycle(); reply.recycle(); }
    }

    static void run(Context context) {
        AppOpsManager manager = context.getSystemService(AppOpsManager.class);
        String pkg = context.getPackageName();
        int uid = Process.myUid();
        boolean started = false;
        try {
            manager.checkPackage(uid, pkg);
            if (manager.unsafeCheckOpNoThrow(OP, uid, pkg) != AppOpsManager.MODE_ALLOWED ||
                    manager.noteOpNoThrow(OP, uid, pkg, null, "container-appops-check") != AppOpsManager.MODE_ALLOWED)
                throw new IllegalStateException("Granted notification AppOp rejected");
            if (manager.startOpNoThrow(OP, uid, pkg, null, "container-appops-check") != AppOpsManager.MODE_ALLOWED)
                throw new IllegalStateException("Own AppOp start failed");
            started = true;
            manager.finishOp(OP, uid, pkg, null);
            started = false;

            denied(() -> manager.checkPackage(uid, "android"));
            denied(() -> manager.checkPackage(1000, pkg));
            denied(() -> manager.noteOpNoThrow(OP, 1000, "android", null, "spoofed-uid"));
            if (manager.noteOpNoThrow(OP, uid, "android", null, "spoofed-package") != AppOpsManager.MODE_ERRORED)
                throw new IllegalStateException("Spoofed package AppOp accepted");

            IBinder service = (IBinder) Class.forName("android.os.ServiceManager")
                    .getMethod("checkService", String.class).invoke(null, "appops");
            if (service == null || !"com.android.internal.app.IAppOpsService".equals(service.getInterfaceDescriptor()))
                throw new IllegalStateException("Missing public AppOps endpoint");
            // IDs/layouts from the pinned public QPR3 Stub. Call real gates,
            // avoiding hidden-API reflection failures in the app process.
            denied(service, 29, p -> { p.writeInt(11); p.writeInt(uid); p.writeInt(AppOpsManager.MODE_ERRORED); });
            denied(service, 30, p -> { p.writeInt(11); p.writeInt(uid); p.writeString(pkg);
                p.writeInt(AppOpsManager.MODE_ERRORED); });
            denied(service, 31, p -> { p.writeInt(0); p.writeString(pkg); });
            if (manager.unsafeCheckOpNoThrow(OP, uid, pkg) != AppOpsManager.MODE_ALLOWED)
                throw new IllegalStateException("Denied AppOps change altered mode");
            Log.i("ContainerHome", "appops package=1 check=1 note=1 start-finish=1 unauthorized=7 mode-unchanged=1 passed");
        } catch (Exception error) { Log.e("ContainerHome", "appops check failed", error); }
        finally { if (started) manager.finishOp(OP, uid, pkg, null); }
    }
}
