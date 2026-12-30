package io.androidcontainer.server;

import android.os.Binder;
import android.os.Process;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;

/** Runs only in guest ART, with the image's services.jar on the same classpath. */
public final class Bootstrap {
    private static native boolean initServerIdentity();
    private static native boolean publishHardware();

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
        if (!publishHardware()) throw new IllegalStateException("Guest virtual hardware registration failed");
        StorageAccess.publish();
        if ("1".equals(System.getenv("AC_SYSTEM_UI"))) InputBridge.start();
        try {
            Class<?> server = Class.forName("com.android.server.SystemServer");
            prefetchServiceJars(server.getClassLoader());
            server.getMethod("main", String[].class).invoke(null, (Object) args);
        } catch (InvocationTargetException e) { throw e.getCause(); }
    }
}
