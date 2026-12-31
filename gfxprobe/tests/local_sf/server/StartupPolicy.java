// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.os.Process;
import android.os.SystemClock;
import java.util.HashSet;
import java.util.Set;

/** Explicit app-private profile for the pinned public Android 13 startup. */
public final class StartupPolicy {
    private static final long STARTED = SystemClock.elapsedRealtime();
    private static final Set<String> ABSENT = Set.of(
            "IpConnectivityMetrics", "NetworkWatchlistService",
            "StartVibratorManagerService", "StartCameraServiceProxy", "StartAudioService",
            "StartSoundTriggerMiddlewareService", "StartSoundTrigger", "StartVoiceRecognitionManager",
            "StartWiredAccessoryManager", "StartMediaSessionService", "StartMediaRouterService",
            "StartMediaCommunicationService", "StartMediaProjectionManager", "StartAdbService",
            "StartNetworkTimeUpdateService", "StartStatsPullAtomService");
    private static final Set<String> OBSERVED = new HashSet<>();
    private static boolean begun;
    private static boolean ready;

    private StartupPolicy() {}

    public static synchronized void begin() {
        if (begun || Process.myUid() != 1000) throw new IllegalStateException("Invalid guest startup");
        begun = true;
        System.err.println("ContainerStartup: public=qpr3 profile=app-data-v1 core-phases=public location=enabled host-controls=0");
    }

    public static synchronized void unavailable(String service) {
        if (!begun || !ABSENT.contains(service) || !OBSERVED.add(service))
            throw new IllegalStateException("Unexpected unavailable guest service: " + service);
        System.err.println("ContainerStartup: absent=" + service);
    }

    public static synchronized void networkReady() {
        if (!begun || ready) throw new IllegalStateException("Invalid guest network readiness");
        ready = true;
        System.err.println("ContainerStartup: network=guest-owned network-stack=absent");
    }

    public static long elapsedSinceStart(long elapsed) {
        return Math.max(0, elapsed - STARTED);
    }
}
