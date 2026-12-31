// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.content.Context;
import android.os.Binder;
import android.os.IBinder;
import java.io.File;
import java.lang.reflect.InvocationTargetException;

/** Explicit guest profile without a credential, GateKeeper or Keystore backend.
 * Does not publish a replacement authenticator or produce authentication tokens.
 */
public final class LockProfile {
    private static volatile boolean configured;

    private LockProfile() {}

    private static void systemOnly() {
        if (Binder.getCallingUid() != 1000)
            throw new SecurityException("Guest system identity required for credential profile");
    }

    private static Object field(Object object, String name) throws ReflectiveOperationException {
        var field = object.getClass().getDeclaredField(name);
        field.setAccessible(true);
        return field.get(object);
    }

    private static void empty(Object service) throws ReflectiveOperationException {
        Object storage = field(service, "mStorage");
        Object hash = storage.getClass().getMethod("readCredentialHash", int.class).invoke(storage, 0);
        int type = hash.getClass().getField("type").getInt(hash);
        long handle = (Long) service.getClass().getMethod("getSyntheticPasswordHandleLocked", int.class)
                .invoke(service, 0);
        if (type != -1 || handle != 0 || (Integer) service.getClass()
                .getMethod("getCredentialTypeInternal", int.class).invoke(service, 0) != -1)
            throw new IllegalStateException("No-credential profile cannot open stored credentials");
    }

    public static synchronized void configure(Object service) throws ReflectiveOperationException {
        systemOnly();
        if (configured || service == null) throw new IllegalStateException("Invalid credential initialization");
        Context context = (Context) field(service, "mContext");
        var property = Class.forName("android.os.SystemProperties").getMethod("get", String.class);
        if (!"none-user0-v1".equals(property.invoke(null, "ro.container.credentials")) ||
                !"plain-user0-v1".equals(property.invoke(null, "ro.container.storage")) ||
                context.getPackageManager().hasSystemFeature("android.software.secure_lock_screen") ||
                (Boolean) Class.forName("android.os.storage.StorageManager")
                        .getMethod("isEncrypted").invoke(null))
            throw new IllegalStateException("Explicit unencrypted, non-secure guest profile required");
        var check = Class.forName("android.os.ServiceManager").getMethod("checkService", String.class);
        for (String name : new String[] {"android.service.gatekeeper.IGateKeeperService",
                "android.security.maintenance", "android.security.authorization",
                "android.system.keystore2.IKeystoreService/default"}) {
            if ((IBinder) check.invoke(null, name) != null)
                throw new IllegalStateException("Unexpected credential backend in absent profile: " + name);
        }
        empty(service);
        configured = true;
        System.err.println("ContainerLock: public=qpr3 profile=none-user0-v1 gatekeeper=absent keystore=absent secure-lock=0");
        if (new File("/data/check-services").isFile()) selfCheck(service);
    }

    public static void onUserUnlocked(int user) {
        systemOnly();
        if (!configured || user != 0) throw new IllegalStateException("Unsupported credential user");
        System.err.println("ContainerLock: user0 storage unlocked; no profile Keystore exists");
    }

    public static void gatekeeperAbsent() {
        systemOnly();
        if (!configured) throw new IllegalStateException("Credential profile not configured");
        System.err.println("ContainerLock: device-setup report unavailable; no guest GateKeeper");
    }

    public static void credentialsUnavailable() {
        if (!configured) throw new IllegalStateException("Credential profile not configured");
        throw new UnsupportedOperationException("Guest credential, token and Keystore backend unavailable");
    }

    private static void unsupported(Object service, String name, Class<?>[] types, Object... args)
            throws ReflectiveOperationException {
        try {
            service.getClass().getMethod(name, types).invoke(service, args);
        } catch (InvocationTargetException error) {
            if (error.getCause() instanceof UnsupportedOperationException) return;
            throw error;
        }
        throw new IllegalStateException("Credential operation unexpectedly succeeded: " + name);
    }

    /** Exercise real privileged service methods only in the offscreen runner. */
    private static void selfCheck(Object service) throws ReflectiveOperationException {
        Class<?> credential = Class.forName("com.android.internal.widget.LockscreenCredential");
        Class<?> progress = Class.forName("com.android.internal.widget.ICheckCredentialProgressCallback");
        Class<?> callback = Class.forName("com.android.internal.widget.LockPatternUtils$EscrowTokenStateChangeCallback");
        Object none = credential.getMethod("createNone").invoke(null);
        Object pin = credential.getMethod("createPin", CharSequence.class).invoke(null, "2468");
        try {
            Class<?>[] set = {credential, credential, int.class};
            unsupported(service, "setLockCredential", set, none, none, 0);
            unsupported(service, "setLockCredential", set, pin, none, 0);
            unsupported(service, "checkCredential", new Class<?>[] {credential, int.class, progress}, pin, 0, null);
            unsupported(service, "verifyCredential", new Class<?>[] {credential, int.class, int.class}, pin, 0, 0);
            unsupported(service, "resetKeyStore", new Class<?>[] {int.class}, 0);
            unsupported(service, "addEscrowToken", new Class<?>[] {byte[].class, int.class, int.class, callback},
                    new byte[] {1, 2, 3}, 0, 0, null);
            unsupported(service, "initializeSyntheticPasswordLocked",
                    new Class<?>[] {byte[].class, credential, int.class}, null, none, 0);
            unsupported(service, "setLockCredentialWithTokenInternalLocked",
                    new Class<?>[] {credential, long.class, byte[].class, int.class}, none, 1L, new byte[] {1}, 0);
            unsupported(service, "unlockUserWithToken",
                    new Class<?>[] {long.class, byte[].class, int.class}, 1L, new byte[] {1}, 0);
            empty(service);
            Object observer = field(service, "mDeviceProvisionedObserver");
            var report = observer.getClass().getMethod("reportDeviceSetupComplete");
            report.setAccessible(true);
            report.invoke(observer);
            System.err.println("ContainerLock: privileged unsupported=9 unchanged=1 setup-without-gatekeeper=1 passed");
        } finally {
            credential.getMethod("zeroize").invoke(none);
            credential.getMethod("zeroize").invoke(pin);
        }
    }
}
