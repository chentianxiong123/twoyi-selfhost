package io.androidcontainer.server;

import android.Manifest;
import android.app.AppOpsManager;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;
import java.lang.reflect.InvocationTargetException;
import java.util.Arrays;

/** Narrow privileged endpoint for the preinstalled guest HOME's consent page. */
final class StorageAccess extends Binder {
    private static final String SERVICE = "container.storage_access";
    private static final String DESCRIPTOR = "io.androidcontainer.IStorageAccess";
    private static final String HOME = "io.androidcontainer.home";
    // Android 13 @SystemApi name; the public compile SDK omits the constant.
    private static final String OP = "android:manage_external_storage";
    private static final int QUERY = IBinder.FIRST_CALL_TRANSACTION, SET = QUERY + 1;

    private StorageAccess() { attachInterface(null, DESCRIPTOR); }

    static void publish() throws ReflectiveOperationException {
        Class.forName("android.os.ServiceManager").getMethod("addService", String.class, IBinder.class)
                .invoke(null, SERVICE, new StorageAccess());
    }

    private static Context context() throws ReflectiveOperationException {
        Class<?> thread = Class.forName("android.app.ActivityThread");
        Object current = thread.getMethod("currentActivityThread").invoke(null);
        return (Context) thread.getMethod("getSystemContext").invoke(current);
    }

    private static void authorize(PackageManager pm, int uid) throws PackageManager.NameNotFoundException {
        ApplicationInfo home = pm.getApplicationInfo(HOME, 0);
        String[] packages = pm.getPackagesForUid(uid);
        // PMS verifies the preinstalled package's signing identity on updates.
        // Reject shared UIDs and any unrelated caller, including guest uid1000.
        if (home.uid != uid || (home.flags & ApplicationInfo.FLAG_SYSTEM) == 0 ||
                packages == null || packages.length != 1 || !HOME.equals(packages[0]))
            throw new SecurityException("Only the guest storage consent page may manage access");
    }

    private static PackageInfo target(PackageManager pm, String name)
            throws PackageManager.NameNotFoundException {
        if (name == null || name.length() > 255 ||
                !name.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z0-9_]+)+"))
            throw new IllegalArgumentException("Invalid guest package");
        PackageInfo info = pm.getPackageInfo(name, PackageManager.GET_PERMISSIONS);
        String[] peers = pm.getPackagesForUid(info.applicationInfo.uid);
        if (info.applicationInfo.uid < 10000 || info.applicationInfo.uid >= 100000 ||
                (info.applicationInfo.flags & ApplicationInfo.FLAG_SYSTEM) != 0 ||
                peers == null || peers.length != 1 || !name.equals(peers[0]) ||
                info.requestedPermissions == null || !Arrays.asList(info.requestedPermissions)
                        .contains(Manifest.permission.MANAGE_EXTERNAL_STORAGE))
            throw new SecurityException("Package is not eligible for guest all files access");
        return info;
    }

    private static void persist() throws ReflectiveOperationException {
        Object service = Class.forName("android.os.ServiceManager")
                .getMethod("getService", String.class).invoke(null, "appops");
        Class<?> type = Class.forName("com.android.server.appop.AppOpsService");
        if (!type.isInstance(service)) throw new IllegalStateException("Guest AppOps is not local");
        // Android 13 normally batches this write for 30 minutes. A container
        // session can end sooner; use its own AtomicFile writer, as the real
        // appops write-settings command does, rather than edit its XML.
        java.lang.reflect.Method write = type.getDeclaredMethod("writeState");
        write.setAccessible(true);
        write.invoke(service);
    }

    @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags)
            throws RemoteException {
        if (code != QUERY && code != SET) return super.onTransact(code, data, reply, flags);
        data.enforceInterface(DESCRIPTOR);
        if ((flags & IBinder.FLAG_ONEWAY) != 0 || reply == null)
            throw new SecurityException("Synchronous consent required");
        String name = data.readString();
        int choice = code == SET ? data.readInt() : -1;
        if (data.dataAvail() != 0 || (code == SET && choice != 0 && choice != 1))
            throw new IllegalArgumentException("Invalid storage access request");
        int caller = Binder.getCallingUid();
        long identity = Binder.clearCallingIdentity();
        try {
            Context context = context();
            PackageManager pm = context.getPackageManager();
            authorize(pm, caller);
            PackageInfo info = target(pm, name);
            AppOpsManager ops = context.getSystemService(AppOpsManager.class);
            if (ops == null) throw new IllegalStateException("Guest AppOps unavailable");
            if (code == SET) {
                int mode = choice == 1 ? AppOpsManager.MODE_ALLOWED : AppOpsManager.MODE_ERRORED;
                AppOpsManager.class.getMethod("setUidMode", String.class, int.class, int.class)
                        .invoke(ops, OP, info.applicationInfo.uid, mode);
            }
            int mode = ops.unsafeCheckOpNoThrow(OP, info.applicationInfo.uid, name);
            boolean allowed = mode == AppOpsManager.MODE_ALLOWED ||
                    (mode == AppOpsManager.MODE_DEFAULT && pm.checkPermission(
                            Manifest.permission.MANAGE_EXTERNAL_STORAGE, name) == PackageManager.PERMISSION_GRANTED);
            if (code == SET) {
                if (allowed != (choice == 1)) throw new IllegalStateException("Guest AppOps change not applied");
                persist();
                System.err.println("ContainerSettings: storage package=" + name + " uid=" +
                        info.applicationInfo.uid + " mode=" + mode + " allowed=" + allowed + " caller=" + caller);
            }
            reply.writeNoException();
            reply.writeString(info.applicationInfo.loadLabel(pm).toString());
            reply.writeInt(info.applicationInfo.uid);
            reply.writeInt(mode);
            reply.writeInt(allowed ? 1 : 0);
            return true;
        } catch (PackageManager.NameNotFoundException e) {
            throw new IllegalArgumentException("Guest package unavailable", e);
        } catch (ReflectiveOperationException e) {
            Throwable cause = e instanceof InvocationTargetException ?
                    ((InvocationTargetException) e).getCause() : e;
            throw new IllegalStateException("Guest storage access service failed", cause);
        } finally {
            Binder.restoreCallingIdentity(identity);
        }
    }
}
