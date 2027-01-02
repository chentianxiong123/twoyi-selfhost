// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;
import java.lang.reflect.Field;

/** Unavailable output state and UI observers; no playback, routing or device backend. */
final class AudioStatus extends Binder {
    private static final String DESCRIPTOR = "android.media.IAudioService";
    private static boolean published;
    private final int navigation, home, load, play, playVolume, unload;
    private boolean reportedEffect;
    private final AudioState state = new AudioState();

    private static int transaction(String method) throws ReflectiveOperationException {
        Field field = Class.forName("android.media.IAudioService$Stub")
                .getDeclaredField("TRANSACTION_" + method);
        field.setAccessible(true);
        int code = field.getInt(null);
        if (code < IBinder.FIRST_CALL_TRANSACTION || code > IBinder.LAST_CALL_TRANSACTION)
            throw new IllegalStateException("Invalid audio transaction: " + method);
        return code;
    }

    private AudioStatus() throws ReflectiveOperationException {
        attachInterface(null, DESCRIPTOR);
        navigation = transaction("areNavigationRepeatSoundEffectsEnabled");
        home = transaction("isHomeSoundEffectEnabled");
        load = transaction("loadSoundEffects");
        play = transaction("playSoundEffect");
        playVolume = transaction("playSoundEffectVolume");
        unload = transaction("unloadSoundEffects");
        java.util.HashSet<Integer> codes = new java.util.HashSet<>();
        for (int code : new int[] { navigation, home, load, play, playVolume, unload })
            if (!codes.add(code)) throw new IllegalStateException("Duplicate audio transaction");
    }

    static void publish() throws ReflectiveOperationException {
        Class<?> manager = Class.forName("android.os.ServiceManager");
        if (manager.getMethod("checkService", String.class).invoke(null, "audio") != null)
            throw new IllegalStateException("Guest audio service already published");
        manager.getMethod("addService", String.class, IBinder.class)
                .invoke(null, "audio", new AudioStatus());
        published = true;
        System.err.println("ContainerAudio: output unavailable; navigation/home sound effects disabled");
    }

    static void requireStatusOnly() {
        if (!published) throw new IllegalStateException("Own unavailable-audio status endpoint required");
    }

    @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags)
            throws RemoteException {
        if (code == play || code == playVolume || code == unload) {
            data.enforceInterface(DESCRIPTOR);
            // The AOSP methods are one-way. Effects carry two 32-bit values
            // (effect + user id / float volume); no FD or object is accepted.
            if (data.dataAvail() != (code == unload ? 0 : 8))
                throw new IllegalArgumentException("Invalid UI sound-effect payload");
            if (code != unload) { data.readInt(); data.readInt(); }
            if (data.dataAvail() != 0 || (flags & IBinder.FLAG_ONEWAY) == 0)
                throw new IllegalArgumentException("Invalid UI sound-effect hint");
            synchronized (this) {
                if (!reportedEffect) {
                    reportedEffect = true;
                    System.err.println("ContainerAudio: UI sound effect discarded; output unavailable");
                }
            }
            return true;
        }
        if (state.onTransact(code, data, reply, flags)) return true;
        // Unknown operations still return UNKNOWN_TRANSACTION. The state
        // endpoint has no playback, routing or host audio control operations.
        if (code != navigation && code != home && code != load)
            return super.onTransact(code, data, reply, flags);
        data.enforceInterface(DESCRIPTOR);
        if (data.dataAvail() != 0 || reply == null || (flags & IBinder.FLAG_ONEWAY) != 0)
            throw new IllegalArgumentException("Invalid audio capability query");
        reply.writeNoException();
        reply.writeInt(0);
        return true;
    }
}
