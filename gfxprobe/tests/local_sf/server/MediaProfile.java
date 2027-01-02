// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.media.MediaRoute2Info;

/** Public media-session/routing state without a connected audio output. */
public final class MediaProfile {
    private static boolean reported;
    private MediaProfile() {}

    public static synchronized MediaRoute2Info disconnectedRoute(MediaRoute2Info source)
            throws ReflectiveOperationException {
        AudioStatus.requireStatusOnly();
        var check = Class.forName("android.os.ServiceManager").getMethod("checkService", String.class);
        for (String name : new String[] { "media.audio_flinger", "media.audio_policy" })
            if (check.invoke(null, name) != null)
                throw new IllegalStateException("Unexpected audio backend in state-only media profile");
        if (!reported) {
            reported = true;
            System.err.println("ContainerMedia: sessions=public routing=public output=absent route=disconnected volume=fixed-zero");
        }
        // Preserve the platform's logical default-route identity. It must not
        // appear as a connected phone speaker when no guest output exists.
        return new MediaRoute2Info.Builder(source.getId(), "Audio output unavailable")
                .addFeatures(source.getFeatures()).setType(0).setConnectionState(0)
                .setVolumeHandling(0).setVolumeMax(0).setVolume(0).build();
    }
}
