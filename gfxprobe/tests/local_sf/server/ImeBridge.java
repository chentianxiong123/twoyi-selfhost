package io.androidcontainer.server;

import android.content.Context;
import android.os.*;
import android.provider.Settings;
import android.view.inputmethod.InputMethodManager;
import io.androidcontainer.input.ImeProtocol;
import static io.androidcontainer.input.ImeProtocol.*;

/** Guest-only broker. Its callbacks accept exactly the installed bridge IME identity. */
final class ImeBridge extends Binder {
    private final int uid;
    private IBinder endpoint;
    private int pid, registration, epoch, serial;
    private ImeBridge(int uid) { this.uid = uid; }
    private static ImeBridge instance;

    static void prepare(Context context) throws Exception {
        int uid = context.getPackageManager().getPackageUid(PACKAGE, 0);
        instance = new ImeBridge(uid);
        Class.forName("android.os.ServiceManager").getMethod("addService", String.class, IBinder.class)
                .invoke(null, SERVICE, instance);
        InputMethodManager manager = context.getSystemService(InputMethodManager.class);
        long deadline = SystemClock.uptimeMillis() + 10000;
        while (manager.getInputMethodList().stream().noneMatch(info -> COMPONENT.equals(info.getId()))) {
            if (SystemClock.uptimeMillis() >= deadline) throw new IllegalStateException("Guest bridge IME not listed");
            SystemClock.sleep(100);
        }
        // SettingsProvider belongs to this guest root, never the phone's resolver.
        String enabled = Settings.Secure.getString(context.getContentResolver(), Settings.Secure.ENABLED_INPUT_METHODS);
        String selected = enabled;
        if (selected == null || selected.isEmpty()) selected = COMPONENT;
        else if (!java.util.Arrays.asList(selected.split(":")).contains(COMPONENT)) selected += ":" + COMPONENT;
        String current = Settings.Secure.getString(context.getContentResolver(), Settings.Secure.DEFAULT_INPUT_METHOD);
        if ((!selected.equals(enabled) &&
                !Settings.Secure.putString(context.getContentResolver(), Settings.Secure.ENABLED_INPUT_METHODS, selected)) ||
                (!COMPONENT.equals(current) &&
                !Settings.Secure.putString(context.getContentResolver(), Settings.Secure.DEFAULT_INPUT_METHOD, COMPONENT)))
            throw new IllegalStateException("Guest bridge IME selection failed");
        System.err.println("ContainerIme: broker ready guest uid=" + uid);
    }

    @Override protected synchronized boolean onTransact(int code, Parcel in, Parcel out, int flags) throws RemoteException {
        if (code != REGISTER && code != REPORT) return super.onTransact(code, in, out, flags);
        in.enforceInterface(TOKEN);
        if (Binder.getCallingUid() != uid) throw new SecurityException("Bridge IME only");
        if (code == REGISTER) {
            IBinder next = in.readStrongBinder();
            if (next == null || in.dataAvail() != 0 || ++registration >= 32767)
                throw new IllegalArgumentException("IME registration");
            endpoint = next; pid = Binder.getCallingPid(); epoch = registration << 16; serial = 0;
            final int registered = registration;
            next.linkToDeath(() -> died(registered), 0);
            out.writeNoException(); out.writeInt(epoch);
        } else {
            if (Binder.getCallingPid() != pid || endpoint == null) throw new SecurityException("Inactive IME process");
            int[] p = in.createIntArray();
            if (!ImeProtocol.valid(p, true) || in.dataAvail() != 0 || p[2] < epoch ||
                    p[2] >>> 16 != registration || (p[2] == epoch && p[3] < serial))
                throw new IllegalArgumentException("IME state");
            epoch = p[2]; serial = p[3];
            if (!InputBridge.reportIme(p)) throw new IllegalStateException("Host input channel closed/full");
            out.writeNoException();
        }
        return true;
    }
    private synchronized void died(int registered) {
        if (registration != registered) return;
        endpoint = null;
        int[] p = packet(STATE, epoch, serial, 0, 0, null);
        InputBridge.reportIme(p);
    }
    static void command(int[] p) throws RemoteException {
        ImeBridge bridge = instance; IBinder endpoint;
        synchronized (bridge) {
            endpoint = bridge.endpoint;
            if (endpoint == null || p[2] != bridge.epoch) {
                System.err.println("ContainerIme: ignored stale host focus epoch=" + p[2]); return;
            }
        }
        Parcel in = Parcel.obtain();
        try {
            in.writeInterfaceToken(TOKEN); in.writeIntArray(p);
            if (!endpoint.transact(COMMAND, in, null, IBinder.FLAG_ONEWAY))
                throw new RemoteException("IME command unavailable");
        } finally { in.recycle(); }
    }
}
