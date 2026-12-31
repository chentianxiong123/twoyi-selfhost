// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.content.Context;
import android.content.Intent;
import android.os.UserManager;
import android.util.Log;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/** Observe the public boot broadcasts and real, distinct user0 storage paths. */
final class UserCheck {
    private static final String FILE = "user-boot-check";

    private static void write(Context context, String value) throws IOException {
        try (var out = context.openFileOutput(FILE, Context.MODE_PRIVATE)) {
            out.write(value.getBytes(StandardCharsets.UTF_8));
        }
    }

    private static String read(File file) throws IOException {
        return new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
    }

    static void receive(Context context, Intent intent) {
        if (!new File("/data/check-services").isFile()) return;
        try {
            Context de = context.createDeviceProtectedStorageContext();
            if (!de.isDeviceProtectedStorage() || context.isDeviceProtectedStorage())
                throw new IllegalStateException("Incorrect user storage contexts");
            String action = intent.getAction();
            if (Intent.ACTION_LOCKED_BOOT_COMPLETED.equals(action)) {
                write(de, "locked-boot-delivered");
                Log.i("ContainerHome", "user locked-boot storage=de passed");
            } else if (Intent.ACTION_BOOT_COMPLETED.equals(action)) {
                UserManager user = context.getSystemService(UserManager.class);
                if (user == null || !user.isUserUnlocked())
                    throw new IllegalStateException("Boot completed with user still locked");
                File deFile = new File(de.getFilesDir(), FILE);
                File ceFile = new File(context.getFilesDir(), FILE);
                if (!"locked-boot-delivered".equals(read(deFile)))
                    throw new IllegalStateException("Locked boot broadcast was not delivered");
                if (deFile.getCanonicalPath().equals(ceFile.getCanonicalPath()) ||
                        !deFile.getCanonicalPath().startsWith("/data/user_de/0/") ||
                        !ceFile.getCanonicalPath().startsWith("/data/user/0/"))
                    throw new IllegalStateException("DE/CE storage paths overlap");
                write(context, "unlocked-ce-write");
                if (!"unlocked-ce-write".equals(read(ceFile)) ||
                        !"locked-boot-delivered".equals(read(deFile)))
                    throw new IllegalStateException("User storage roundtrip failed");
                Log.i("ContainerHome", "user locked-boot=1 unlocked=1 de=1 ce=1 separate=1 passed");
            }
        } catch (Exception error) {
            Log.e("ContainerHome", "user lifecycle check failed", error);
        }
    }
}
