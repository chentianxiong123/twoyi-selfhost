// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.os.Process;
import java.nio.ByteBuffer;

/** App-private process profile. Kernel identities and host memory policy stay unchanged. */
public final class ProcessPolicy {
    private static boolean lmkdReported;
    private static boolean reconnectReported;
    private static int isolatedReports;
    private static int persistentReports;

    private ProcessPolicy() {}

    public static void begin() {
        if (Process.myUid() != 1000) throw new IllegalStateException("Invalid guest process authority");
        System.err.println("ContainerProcess: public=qpr3 zygote=authenticated linux-uid=shared lmkd=absent app-zygote=absent home=public");
    }

    public static synchronized boolean lmkdUnavailable(ByteBuffer request, ByteBuffer reply) {
        if (!lmkdReported) {
            lmkdReported = true;
            System.err.println("ContainerProcess: low-memory daemon unavailable; command not applied");
        }
        // False is the platform failure result; never fabricate counters or ACKs.
        return false;
    }

    public static synchronized void lmkdReconnectUnavailable() {
        if (!reconnectReported) {
            reconnectReported = true;
            System.err.println("ContainerProcess: low-memory reconnect disabled; no guest daemon");
        }
    }

    public static void checkMountMode(int mode) {
        // Fixed public QPR3 modes 0..4; there is no per-process mount namespace.
        // Existing app-private storage access checks remain responsible for access.
        if (mode < 0 || mode > 4)
            throw new UnsupportedOperationException("Unavailable guest storage view: " + mode);
    }

    public static synchronized Object primaryForIsolated(Object existingHosting) {
        if (existingHosting == null) throw new IllegalArgumentException("Missing service hosting");
        if (isolatedReports++ < 4)
            System.err.println("ContainerProcess: isolated service retains primary/WebView hosting; no app preload");
        // Preserve the public WebView-specific hosting record if already selected.
        // Other isolated services keep the primary record and their isolated UID.
        return existingHosting;
    }

    public static synchronized void persistentAlreadyRunning() {
        if (persistentReports++ < 4)
            System.err.println("ContainerProcess: existing persistent process retained");
    }
}
