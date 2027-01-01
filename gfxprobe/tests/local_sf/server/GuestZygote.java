package io.androidcontainer.server;

import android.net.LocalServerSocket;
import android.os.Process;
import java.io.FileDescriptor;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;

/** Guest ART fork server. The image supplies command parsing and ActivityThread. */
public final class GuestZygote {
    private static native boolean init();

    private static Method method(Class<?> owner, String name, Class<?>... types)
            throws ReflectiveOperationException {
        Method result = owner.getDeclaredMethod(name, types);
        result.setAccessible(true);
        return result;
    }

    public static void main(String[] args) throws Throwable {
        System.loadLibrary("container_server");
        if (!init()) throw new IllegalStateException("Guest Zygote initialization failed");
        Class<?> runtime = Class.forName("com.android.internal.os.RuntimeInit");
        method(runtime, "preForkInit").invoke(null);
        // The platform brackets shared resource/WebView preparation with
        // these hooks. They warm ICU/locale/date-format caches once before
        // apps fork, and restore the normal cache policy afterwards.
        Class<?> hooks = Class.forName("dalvik.system.ZygoteHooks");
        long sharedPreloading = android.os.SystemClock.uptimeMillis();
        method(hooks, "onBeginPreload").invoke(null);
        try {
            // Reuse the platform's shared drawable/color-state cache. Preparing it
            // in this fork server avoids decoding the same framework resources in
            // every app. No GPU context or application/provider is created here.
            long preloading = android.os.SystemClock.uptimeMillis();
            method(Class.forName("com.android.internal.os.ZygoteInit"), "preloadResources").invoke(null);
            System.err.println("GuestZygote: resource preload elapsedMs="
                    + (android.os.SystemClock.uptimeMillis() - preloading));
            // Match ZygoteInit's platform WebView preparation before any app fork.
            // The reservation is inherited by apps, not a host WebView instance.
            Class.forName("android.webkit.WebViewFactory")
                    .getMethod("prepareWebViewInZygote").invoke(null);
        } finally {
            method(hooks, "onEndPreload").invoke(null);
        }
        System.err.println("GuestZygote: shared preload elapsedMs="
                + (android.os.SystemClock.uptimeMillis() - sharedPreloading));
        FileDescriptor fd = new FileDescriptor();
        method(FileDescriptor.class, "setInt$", int.class).invoke(fd,
                Integer.parseInt(System.getenv("ANDROID_SOCKET_zygote")));
        LocalServerSocket socket = new LocalServerSocket(fd);
        Class<?> type = Class.forName("com.android.internal.os.ZygoteServer");
        Constructor<?> constructor = type.getDeclaredConstructor();
        constructor.setAccessible(true);
        Object server = constructor.newInstance(); // No USAP pool or privileged native init.
        Field field = type.getDeclaredField("mZygoteSocket");
        field.setAccessible(true);
        field.set(server, socket);
        field = type.getDeclaredField("mCloseSocketFd");
        field.setAccessible(true);
        field.setBoolean(server, true);
        // The default uses software ViewRootImpl producers. The explicit HWUI
        // session gives apps separate GPU connections. Set this before the
        // target SDK's hidden API policy; target APKs/manifests stay unchanged.
        boolean hwui = new java.io.File("/data/app-hwui").isFile();
        Class.forName("android.view.ThreadedRenderer").getField("sRendererEnabled").setBoolean(null, hwui);
        System.err.println("GuestZygote: app renderer=" + (hwui ? "hwui" : "software") + " compositor=gpu");
        System.err.println("GuestZygote: accepting arm64-v8a pid=" + Process.myPid());
        try {
            Runnable child = (Runnable) method(type, "runSelectLoop", String.class)
                    .invoke(server, "arm64-v8a");
            if (child == null) throw new IllegalStateException("Zygote loop returned without child");
            // handleChildProc has already run RuntimeInit.commonInit here;
            // install after its handlers, before the original app main runs.
            // A child zygote has not entered RuntimeInit.commonInit and must
            // remain a fork server. Its renderer children use platform init.
            if (Process.myUid() != 1053) GuestDiagnostics.install();
            child.run();
        } catch (InvocationTargetException e) { throw e.getCause(); }
        finally { socket.close(); }
    }
}
