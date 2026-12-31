// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.os.Binder;
import java.io.File;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.nio.file.Files;

/** In-process, directory-only backend for the public StorageManagerService.
 * Never published as a vold Binder service and never marks a daemon connected.
 * The host APK prepares user0 directories before starting guest ART.
 */
public final class PlainStorage implements InvocationHandler {
    private final Binder identity = new Binder();

    private static void systemOnly() {
        if (Binder.getCallingUid() != 1000)
            throw new SecurityException("Guest system identity required for plain storage");
    }

    public static void prepare(String uuid, int user, int serial, int flags) {
        systemOnly();
        if (uuid != null || user != 0)
            throw new UnsupportedOperationException("Only prepared internal user0 storage is available");
        if (serial < 0 || flags == 0 || (flags & ~3) != 0)
            throw new IllegalArgumentException("Invalid plain storage preparation");
        for (int bit = 1; bit <= 2; bit <<= 1) {
            if ((flags & bit) == 0) continue;
            String kind = bit == 1 ? "de" : "ce";
            for (String name : new String[] {"user_" + kind, "system_" + kind, "misc_" + kind}) {
                // Android calls credential-encrypted user storage /data/user.
                if ("user_ce".equals(name)) name = "user";
                File dir = new File("/data/" + name + "/0");
                if (Files.isSymbolicLink(dir.toPath()) || !dir.isDirectory() ||
                        !dir.canRead() || !dir.canWrite())
                    throw new IllegalStateException("Prepared guest storage unavailable: " + dir);
            }
        }
    }

    public static Object connect() throws ReflectiveOperationException {
        systemOnly();
        String mode = (String) Class.forName("android.os.SystemProperties")
                .getMethod("get", String.class).invoke(null, "ro.container.storage");
        boolean encrypted = (Boolean) Class.forName("android.os.storage.StorageManager")
                .getMethod("isFileEncryptedNativeOrEmulated").invoke(null);
        if (!"plain-user0-v1".equals(mode) || encrypted)
            throw new IllegalStateException("Explicit unencrypted guest storage profile required");
        prepare(null, 0, 0, 3);
        Class<?> type = Class.forName("android.os.IVold");
        Object backend = Proxy.newProxyInstance(type.getClassLoader(), new Class<?>[] {type}, new PlainStorage());
        System.err.println("ContainerStorage: public QPR3 service; prepared user0; vold=absent storaged=absent encryption=0 checkpoint=0 mount=0");
        return backend;
    }

    public static void unsupported(String operation) {
        systemOnly();
        throw new UnsupportedOperationException("Plain guest storage has no " + operation + " backend");
    }

    @Override public Object invoke(Object proxy, Method method, Object[] args) {
        String name = method.getName();
        if (method.getDeclaringClass() == Object.class) {
            if ("toString".equals(name)) return "ContainerPlainStorage(user0, no daemon)";
            if ("hashCode".equals(name)) return System.identityHashCode(proxy);
            if ("equals".equals(name)) return proxy == args[0];
        }
        // supportsCheckpoint is a public capability query. Other framework
        // methods retain their own permission gates before reaching here.
        switch (name) {
            case "supportsCheckpoint":
            case "supportsBlockCheckpoint":
            case "supportsFileCheckpoint":
            case "needsCheckpoint": return false;
            default: break;
        }
        systemOnly();
        switch (name) {
            case "asBinder": return identity; // local interface only; no registration
            case "prepareUserStorage":
                prepare((String) args[0], (Integer) args[1], (Integer) args[2], (Integer) args[3]);
                return null;
            case "onUserStarted":
                prepare(null, (Integer) args[0], 0, 3);
                return null;
            case "monitor": return null; // no external daemon to monitor
            case "onSecureKeyguardStateChanged":
                if ((Boolean) args[0]) unsupported("encrypted keyguard");
                return null;
            case "commitChanges":
                // Boot calls commit even when supportsCheckpoint() is false.
                System.err.println("ContainerStorage: boot commit skipped; no checkpoint exists");
                return null;
            default:
                System.err.println("ContainerStorage: unsupported operation=" + name);
                unsupported(name);
                return null;
        }
    }
}
