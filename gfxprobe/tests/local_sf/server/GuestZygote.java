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
        // SF owns the GPU channel in this profile. Inherit ViewRootImpl's
        // software path before specialization applies the target SDK's hidden
        // API policy. Target APKs and their manifests remain unchanged.
        Class.forName("android.view.ThreadedRenderer").getField("sRendererEnabled").setBoolean(null, false);
        System.err.println("GuestZygote: app renderer=software compositor=gpu");
        System.err.println("GuestZygote: accepting arm64-v8a pid=" + Process.myPid());
        try {
            Runnable child = (Runnable) method(type, "runSelectLoop", String.class)
                    .invoke(server, "arm64-v8a");
            if (child == null) throw new IllegalStateException("Zygote loop returned without child");
            child.run();
        } catch (InvocationTargetException e) { throw e.getCause(); }
        finally { socket.close(); }
    }
}
