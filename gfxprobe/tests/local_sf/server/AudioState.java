// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.content.Context;
import android.media.AudioAttributes;
import android.os.Binder;
import android.os.IBinder;
import android.os.IInterface;
import android.os.Parcel;
import android.os.Parcelable;
import android.os.RemoteCallbackList;
import java.util.Collections;
import java.util.HashMap;
import java.util.Map;

/** State of an unavailable guest audio backend, plus real observer ownership.
 * No host service, audio device, playback, volume mutation or route selection
 * is exposed. A fixed zero volume is the only supported volume state.
 */
final class AudioState {
    private static final int MAX_OBSERVERS = 64;
    private final Map<Integer, String> methods = new HashMap<>();
    private final Map<String, RemoteCallbackList<Peer>> observers = new HashMap<>();
    private Object volumePolicy;

    private static final class Peer implements IInterface {
        final IBinder binder;
        final int uid;
        boolean visible;
        Peer(IBinder binder) { this.binder = binder; uid = Binder.getCallingUid(); }
        @Override public IBinder asBinder() { return binder; }
    }

    AudioState() throws ReflectiveOperationException {
        Class<?> stub = Class.forName("android.media.IAudioService$Stub");
        for (String name : new String[] {
                "isVolumeFixed", "isMasterMute", "isMicrophoneMuted", "isStreamMute",
                "isBluetoothA2dpOn", "isBluetoothScoOn", "isCameraSoundForced",
                "getRingerModeInternal", "getRingerModeExternal", "getMode",
                "getStreamMinVolume", "getStreamMaxVolume", "getStreamVolume",
                "getLastAudibleStreamVolume", "getDeviceMaskForStream", "getUiSoundsStreamType",
                "getActivePlaybackConfigurations", "getActiveRecordingConfigurations",
                "getMutingExpectedDevice", "getDevicesForAttributes",
                "startWatchingRoutes", "registerPlaybackCallback", "unregisterPlaybackCallback",
                "registerRecordingCallback", "unregisterRecordingCallback",
                "registerModeDispatcher", "unregisterModeDispatcher",
                "registerMuteAwaitConnectionDispatcher", "setVolumeController",
                "notifyVolumeControllerVisible", "setVolumePolicy", "setRingtonePlayer",
                "getRingtonePlayer" }) {
            var field = stub.getDeclaredField("TRANSACTION_" + name);
            field.setAccessible(true);
            int code = field.getInt(null);
            if (code < IBinder.FIRST_CALL_TRANSACTION || code > IBinder.LAST_CALL_TRANSACTION ||
                    methods.put(code, name) != null)
                throw new IllegalStateException("Invalid public audio ABI: " + name);
        }
    }

    private static void complete(Parcel data) {
        if (data.dataAvail() != 0) throw new IllegalArgumentException("Trailing audio state data");
    }

    private static int stream(Parcel data) {
        int value = data.readInt();
        if (value < 0 || value > 11) throw new IllegalArgumentException("Invalid audio stream");
        return value;
    }

    private static void privileged() {
        if (Binder.getCallingUid() == 1000) return;
        try {
            Class<?> thread = Class.forName("android.app.ActivityThread");
            Context context = (Context) thread.getMethod("getSystemContext").invoke(
                    thread.getMethod("currentActivityThread").invoke(null));
            context.enforceCallingPermission("android.permission.STATUS_BAR_SERVICE",
                    "Guest SystemUI audio observation required");
        } catch (ReflectiveOperationException e) { throw new IllegalStateException(e); }
    }

    private int count() {
        int count = 0;
        for (var list : observers.values()) count += list.getRegisteredCallbackCount();
        return count;
    }

    // A death notification can change callback indices even while our own
    // monitor is held. Use the platform's stable snapshot for all searches.
    private static Peer find(RemoteCallbackList<Peer> list, IBinder binder) {
        int size = list.beginBroadcast();
        try {
            for (int i = 0; i < size; i++) {
                Peer peer = list.getBroadcastItem(i);
                if (binder == null || binder.equals(peer.binder)) return peer;
            }
            return null;
        } finally { list.finishBroadcast(); }
    }

    /** RemoteCallbackList removes dead clients; callers cannot remove another UID's observer. */
    private synchronized void observe(String kind, IBinder binder, boolean add, boolean singleton) {
        if (binder == null) {
            if (!singleton) throw new IllegalArgumentException("Null audio observer");
            var list = observers.get(kind);
            if (list != null) {
                Peer peer = find(list, null);
                if (peer != null && peer.uid != Binder.getCallingUid())
                    throw new SecurityException("Foreign audio observer");
                list.kill(); observers.remove(kind);
            }
            return;
        }
        var list = observers.computeIfAbsent(kind, ignored -> new RemoteCallbackList<>());
        Peer peer = find(list, binder);
        if (peer != null) {
            if (peer.uid != Binder.getCallingUid()) throw new SecurityException("Foreign audio observer");
            if (!add) list.unregister(peer);
            return;
        }
        if (!add) return;
        if (singleton && list.getRegisteredCallbackCount() != 0)
            throw new IllegalStateException("Audio UI observer already owned");
        if (count() >= MAX_OBSERVERS) throw new IllegalStateException("Audio observer limit");
        if (!list.register(new Peer(binder))) throw new IllegalStateException("Dead audio observer");
        System.err.println("ContainerAudio: observer=" + kind + " uid=" + Binder.getCallingUid() +
                " live=" + count() + " output=absent");
    }

    private synchronized IBinder ringtonePlayer() {
        var list = observers.get("ringtone");
        Peer peer = list == null ? null : find(list, null);
        return peer == null ? null : peer.binder;
    }

    private synchronized void volumeUiVisible(IBinder binder, boolean visible) {
        var list = observers.get("volume-ui");
        Peer peer = list == null || binder == null ? null : find(list, binder);
        if (peer == null || peer.uid != Binder.getCallingUid())
            throw new SecurityException("Unowned volume UI observer");
        peer.visible = visible;
    }

    boolean onTransact(int code, Parcel data, Parcel reply, int flags) {
        String name = methods.get(code);
        if (name == null) return false;
        boolean oneway = name.startsWith("unregister");
        if (((flags & IBinder.FLAG_ONEWAY) != 0) != oneway || (!oneway && reply == null))
            throw new IllegalArgumentException("Invalid audio state call mode");
        data.enforceInterface("android.media.IAudioService");
        int value = 0;
        switch (name) {
            case "isStreamMute": stream(data); // all guest streams have no output
            case "isVolumeFixed": case "isMasterMute": case "isMicrophoneMuted":
                value = 1; break;
            case "getStreamMinVolume": case "getStreamMaxVolume": case "getStreamVolume":
            case "getLastAudibleStreamVolume": case "getDeviceMaskForStream":
                stream(data); break;
            case "getUiSoundsStreamType": value = 1; break; // logical STREAM_SYSTEM, no backend
            case "getDevicesForAttributes":
                if (data.readTypedObject(AudioAttributes.CREATOR) == null)
                    throw new IllegalArgumentException("Null audio attributes");
                break;
            case "startWatchingRoutes":
            case "registerPlaybackCallback": case "unregisterPlaybackCallback":
            case "registerRecordingCallback": case "unregisterRecordingCallback":
            case "registerModeDispatcher": case "unregisterModeDispatcher":
            case "registerMuteAwaitConnectionDispatcher":
            case "setVolumeController": case "setRingtonePlayer": {
                IBinder callback = data.readStrongBinder();
                boolean add = !name.startsWith("unregister");
                boolean single = name.equals("setVolumeController") || name.equals("setRingtonePlayer");
                if (single) privileged();
                if (name.equals("registerMuteAwaitConnectionDispatcher")) add = data.readBoolean();
                complete(data);
                String kind = name.contains("Playback") ? "playback" : name.contains("Recording") ? "recording" :
                        name.contains("Mode") ? "mode" : name.contains("MuteAwait") ? "mute-await" :
                        name.contains("VolumeController") ? "volume-ui" : name.contains("Ringtone") ? "ringtone" : "routes";
                observe(kind, callback, add, single);
                break;
            }
            case "notifyVolumeControllerVisible":
                privileged();
                IBinder controller = data.readStrongBinder();
                boolean visible = data.readBoolean();
                complete(data);
                volumeUiVisible(controller, visible);
                break;
            case "setVolumePolicy":
                privileged();
                try {
                    var creator = (Parcelable.Creator<?>) Class.forName("android.media.VolumePolicy")
                            .getField("CREATOR").get(null);
                    Object policy = data.readTypedObject(creator);
                    complete(data);
                    synchronized (this) { volumePolicy = policy; }
                } catch (ReflectiveOperationException e) { throw new IllegalStateException(e); }
                break;
            default: break; // fixed-state query; no parameters
        }
        complete(data);
        if (oneway) return true;
        reply.writeNoException();
        switch (name) {
            case "getActivePlaybackConfigurations": case "getActiveRecordingConfigurations":
            case "getDevicesForAttributes":
                reply.writeTypedList(Collections.emptyList()); break;
            case "getRingtonePlayer": reply.writeStrongBinder(ringtonePlayer()); break;
            case "setVolumeController": case "setRingtonePlayer": case "setVolumePolicy":
            case "notifyVolumeControllerVisible": case "registerPlaybackCallback":
            case "registerRecordingCallback": case "registerModeDispatcher":
            case "registerMuteAwaitConnectionDispatcher": break;
            default: reply.writeInt(value); // includes null AudioRoutesInfo / AudioDeviceAttributes
        }
        return true;
    }
}
