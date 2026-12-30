package io.androidcontainer.server;

import android.app.ActivityManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;
import java.lang.reflect.InvocationTargetException;

/** Only our preinstalled recents UI may close an ordinary guest application task. */
final class DesktopTasks extends Binder {
    private static final String RECENTS = "com.android.launcher3";
    private static final String TOKEN = "io.androidcontainer.IDesktopTasks";
    private DesktopTasks() { attachInterface(null, TOKEN); }
    static void publish() throws ReflectiveOperationException {
        Class.forName("android.os.ServiceManager").getMethod("addService", String.class, IBinder.class)
                .invoke(null, "container.desktop_tasks", new DesktopTasks());
    }
    @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
        if (code != IBinder.FIRST_CALL_TRANSACTION) return super.onTransact(code, data, reply, flags);
        data.enforceInterface(TOKEN);
        int task = data.readInt(), caller = Binder.getCallingUid();
        if (task < 0 || data.dataAvail() != 0 || reply == null || (flags & IBinder.FLAG_ONEWAY) != 0)
            throw new IllegalArgumentException("Invalid desktop task request");
        long token = Binder.clearCallingIdentity();
        try {
            Class<?> thread = Class.forName("android.app.ActivityThread");
            Context context = (Context) thread.getMethod("getSystemContext").invoke(
                    thread.getMethod("currentActivityThread").invoke(null));
            PackageManager pm = context.getPackageManager();
            ApplicationInfo own = pm.getApplicationInfo(RECENTS, 0);
            String[] packages = pm.getPackagesForUid(caller);
            if (own.uid != caller || (own.flags & ApplicationInfo.FLAG_SYSTEM) == 0 ||
                    packages == null || packages.length != 1 || !RECENTS.equals(packages[0]))
                throw new SecurityException("Only the guest recents UI may close a task");
            boolean allowed = false;
            for (ActivityManager.RecentTaskInfo item : context.getSystemService(ActivityManager.class).getRecentTasks(64, 0)) {
                ComponentName base = item.baseIntent.getComponent();
                if (item.taskId != task || base == null ||
                        item.getClass().getField("userId").getInt(item) != 0 ||
                        item.getClass().getField("displayId").getInt(item) != 0 ||
                        RECENTS.equals(base.getPackageName()) || "io.androidcontainer.home".equals(base.getPackageName()) ||
                        "com.android.systemui".equals(base.getPackageName())) continue;
                ApplicationInfo target = pm.getApplicationInfo(base.getPackageName(), 0);
                allowed = target.uid >= 10000 && target.uid < 100000 &&
                        pm.getLaunchIntentForPackage(base.getPackageName()) != null;
                break;
            }
            if (!allowed) throw new SecurityException("Not an ordinary guest application task");
            Object manager = Class.forName("android.app.ActivityTaskManager").getMethod("getService").invoke(null);
            boolean removed = (Boolean) Class.forName("android.app.IActivityTaskManager")
                    .getMethod("removeTask", int.class).invoke(manager, task);
            System.err.println("ContainerTasks: removed task=" + task + " result=" + removed + " caller=" + caller);
            reply.writeNoException(); reply.writeInt(removed ? 1 : 0); return true;
        } catch (PackageManager.NameNotFoundException e) {
            throw new IllegalArgumentException("Guest task package unavailable", e);
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException("Guest task close failed",
                    e instanceof InvocationTargetException ? ((InvocationTargetException)e).getCause() : e);
        } finally { Binder.restoreCallingIdentity(token); }
    }
}
