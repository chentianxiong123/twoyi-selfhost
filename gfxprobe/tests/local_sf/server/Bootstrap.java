package io.androidcontainer.server;

import android.os.Binder;
import android.os.Process;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;

/** Runs only in guest ART, with the image's services.jar on the same classpath. */
public final class Bootstrap {
    private static native boolean initServerIdentity();
    private static native boolean publishHardware();
    private static native boolean bindGuestPower(Class<?> offlineVpn);

    private static void prefetchServiceJars(ClassLoader parent) throws ReflectiveOperationException {
        // Zygote normally prepares these before entering SystemServer. Preserve
        // its per-APEX loaders when using this independent app_process entry.
        String paths = System.getenv("STANDALONE_SYSTEMSERVER_JARS");
        if (paths == null || paths.isEmpty()) throw new IllegalStateException("Missing standalone jars");
        Method create = Class.forName("com.android.internal.os.SystemServerClassLoaderFactory")
                .getDeclaredMethod("createClassLoader", String.class, ClassLoader.class);
        create.setAccessible(true);
        String[] jars = paths.split(":");
        for (String jar : jars) create.invoke(null, jar, parent);
        System.err.println("Bootstrap: standalone service loaders=" + jars.length);
    }

    public static void main(String[] args) throws Throwable {
        int linuxUid = Process.myUid();
        System.loadLibrary("container_server");
        if (!initServerIdentity() || Process.myUid() != 1000 || Binder.getCallingUid() != 1000 ||
                (int) Process.class.getDeclaredMethod("getUidForPid", int.class).invoke(null, Process.myPid()) != 1000 ||
                Binder.getCallingPid() != Process.myPid()) {
            throw new IllegalStateException("Guest server identity initialization failed");
        }
        System.err.println("Bootstrap: Linux uid=" + linuxUid + " guest server uid=" + Process.myUid()
                + " local Binder uid=" + Binder.getCallingUid());
        // SystemServer owns a separate codec context for hardware Canvas and
        // task effects. It must never borrow SurfaceFlinger's command channel.
        boolean hwui = new java.io.File("/data/app-hwui").isFile();
        Class.forName("android.view.ThreadedRenderer").getField("sRendererEnabled").setBoolean(null, hwui);
        System.err.println("Bootstrap: server renderer=" + (hwui ? "hwui" : "software"));
        if (!publishHardware()) throw new IllegalStateException("Guest virtual hardware registration failed");
        AudioStatus.publish();
        StorageAccess.publish();
        if (new java.io.File("/data/desktop-mode").isFile()) DesktopTasks.publish();
        if ("1".equals(System.getenv("AC_SYSTEM_UI"))) InputBridge.start();
        try {
            Class<?> server = Class.forName("com.android.server.SystemServer");
            prefetchServiceJars(server.getClassLoader());
            // Same loader as SystemServer.run(): ART will not repeat JNI_OnLoad.
            System.loadLibrary("android_servers");
            Class<?> offlineVpn = null;
            try {
                offlineVpn = Class.forName("com.android.server.TwoyiOfflineVpnManagerService",
                        false, server.getClassLoader());
            } catch (ClassNotFoundException ignored) { /* standard services.jar */ }
            if (!bindGuestPower(offlineVpn)) throw new IllegalStateException("Guest power setup failed");
            server.getMethod("main", String[].class).invoke(null, (Object) args);
        } catch (InvocationTargetException e) { throw e.getCause(); }
    }
}
