// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.content.Context;
import android.net.wifi.WifiManager;
import android.os.*;
import android.util.Log;
import java.util.ArrayList;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Public feature discovery and independent app-to-service Binder checks.
 * Does not scan, enable, disable or otherwise operate the host's radio.
 */
final class WifiCheck {
    private interface Payload { void write(Parcel p); }
    private interface Response { void read(Parcel p); }
    private static final Payload EMPTY = p -> {};
    private static final Response VOID = p -> {};

    private static void call(IBinder service, String descriptor, int code, Payload write,
            Response read, int expected) throws Exception {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken(descriptor); write.write(data);
            if (!service.transact(code, data, reply, 0)) throw new IllegalStateException("Unknown Wi-Fi call");
            try { reply.readException(); }
            catch (SecurityException e) { if (expected == 1) return; throw e; }
            catch (IllegalArgumentException e) { if (expected == 3) return; throw e; }
            catch (IllegalStateException e) { if (expected == 4) return; throw e; }
            if (expected != 0) throw new IllegalStateException("Missing Wi-Fi denial " + expected);
            read.read(reply);
            if (reply.dataAvail() != 0) throw new IllegalStateException("Trailing Wi-Fi reply bytes");
        } finally { data.recycle(); reply.recycle(); }
    }

    private static void wifi(IBinder service, int code, Payload write, Response read, int expected) throws Exception {
        call(service, "android.net.wifi.IWifiManager", code, write, read, expected);
    }

    private static IBinder service(String name) throws Exception {
        IBinder result = (IBinder)Class.forName("android.os.ServiceManager")
                .getMethod("checkService", String.class).invoke(null, name);
        if (result == null) throw new IllegalStateException("Missing " + name);
        return result;
    }

    private static void expect(boolean value, String what) {
        if (!value) throw new IllegalStateException(what);
    }

    private static final class Result extends Binder {
        final String descriptor;
        final CountDownLatch ready = new CountDownLatch(1);
        volatile int value = -1;
        Result(String name) { descriptor = "android.net.wifi." + name; }
        @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) {
            if (!descriptor.endsWith("IActionListener") || code == 2) {
                data.enforceInterface(descriptor); value = data.readInt(); ready.countDown(); return true;
            }
            return false;
        }
        void expect(int expected) throws Exception {
            if (!ready.await(4, TimeUnit.SECONDS) || value != expected)
                throw new IllegalStateException("Wi-Fi oneway result " + value + " expected " + expected);
        }
    }

    private static void oneway(IBinder service, int code, Payload write) throws Exception {
        Parcel data = Parcel.obtain();
        try {
            data.writeInterfaceToken("android.net.wifi.IWifiManager"); write.write(data);
            if (!service.transact(code, data, null, IBinder.FLAG_ONEWAY))
                throw new IllegalStateException("Unknown oneway Wi-Fi call");
        } finally { data.recycle(); }
    }

    static void run(Context context) {
        ArrayList<IBinder> tokens = new ArrayList<>();
        IBinder wifi = null;
        try {
            wifi = service("wifi");
            String name = context.getPackageName();
            WifiManager manager = context.getSystemService(WifiManager.class);
            // The unmodified public framework deliberately returns no manager
            // without FEATURE_WIFI. Keep this truthful discovery gate intact.
            expect(!context.getPackageManager().hasSystemFeature("android.hardware.wifi") && manager == null,
                    "Guest advertised a Wi-Fi radio");
            wifi(wifi, 0x26, EMPTY, p -> expect(p.readInt() == WifiManager.WIFI_STATE_DISABLED,
                    "Guest radio was enabled"), 0);
            wifi(wifi, 0x24, p -> { p.writeString(name); p.writeString(null); }, p -> {
                // Fixed QPR3 WifiInfo wire prefix. Its CREATOR is hidden from
                // the app SDK; do not relax hidden-API policy for this check.
                expect(p.readInt() == 1 && p.readInt() == -1 && p.readInt() <= -100,
                        "Guest radio advertised a connection");
                for (int i = 0; i < 4; i++) p.readInt(); // link speeds and frequency
                expect(p.readByte() == 0 && p.readInt() == 0 && p.readString() == null,
                        "Guest radio advertised IP/SSID/BSSID");
                expect("02:00:00:00:00:00".equals(p.readString()), "Guest exposed a hardware MAC");
                p.setDataPosition(p.dataSize()); // later fields are outside this prefix check
            }, 0);
            for (boolean enabled : new boolean[]{true, false})
                wifi(wifi, 0x25, p -> { p.writeString(name); p.writeBoolean(enabled); },
                        p -> expect(!p.readBoolean(), "Guest Wi-Fi toggle reported success"), 0);
            wifi(wifi, 0x1f, p -> { p.writeString(name); p.writeString(null); },
                    p -> expect(!p.readBoolean(), "Guest scan reported success"), 0);
            wifi(wifi, 1, EMPTY, p -> expect(p.readLong() == 0, "Guest Wi-Fi features"), 0);
            wifi(wifi, 0x57, EMPTY, p -> expect(p.readInt() == 0, "Guest radio current network"), 0);
            // Spoofed caller package, fine-location data, privileged controls and MAC query.
            wifi(wifi, 0x25, p -> { p.writeString("android"); p.writeBoolean(true); }, VOID, 1);
            wifi(wifi, 0x20, p -> { p.writeString(name); p.writeString(null); }, VOID, 1);
            wifi(wifi, 0x56, p -> p.writeString(name), VOID, 1);
            wifi(wifi, 0x41, p -> { p.writeInt(0); p.writeString(name); }, VOID, 1);
            wifi(wifi, 0x6b, EMPTY, VOID, 1);
            wifi(wifi, 0x5e, p -> p.writeStrongBinder(new Binder()), VOID, 1);
            wifi(wifi, 0x75, p -> p.writeStrongBinder(null), VOID, 3);
            // All four public oneway operations answer, even without admin permission.
            for (int code : new int[]{0x72, 0x73, 0x74}) {
                Result result = new Result("IActionListener");
                oneway(wifi, code, p -> {
                    if (code != 0x74) p.writeInt(0); // null WifiConfiguration
                    if (code != 0x73) p.writeInt(-1);
                    p.writeStrongBinder(result);
                    if (code != 0x74) p.writeString(name);
                });
                result.expect(9);
            }
            Result energy = new Result("IOnWifiActivityEnergyInfoListener");
            oneway(wifi, 2, p -> p.writeStrongBinder(energy)); energy.expect(0); // absent typed sample
            // Passive scan callbacks: duplicate must not consume a slot, and
            // releasing registrations must restore the bounded per-UID capacity.
            for (int i = 0; i < 16; i++) {
                IBinder token = new Binder(); tokens.add(token);
                wifi(wifi, 0x75, p -> p.writeStrongBinder(token), VOID, 0);
            }
            wifi(wifi, 0x75, p -> p.writeStrongBinder(tokens.get(0)), VOID, 0);
            wifi(wifi, 0x75, p -> p.writeStrongBinder(new Binder()), VOID, 4);
            for (IBinder token : tokens) wifi(wifi, 0x76, p -> p.writeStrongBinder(token), VOID, 0);
            tokens.clear();
            IBinder restored = new Binder(); tokens.add(restored);
            wifi(wifi, 0x75, p -> p.writeStrongBinder(restored), VOID, 0);
            wifi(wifi, 0x76, p -> p.writeStrongBinder(restored), VOID, 0); tokens.clear();
            IBinder scanner = service("wifiscanner");
            call(scanner, "android.net.wifi.IWifiScanner", 3, EMPTY,
                    p -> expect(!p.readBoolean(), "Guest scanning active"), 0);
            call(scanner, "android.net.wifi.IWifiScanner", 1, EMPTY, VOID, 1);
            Log.i("ContainerHome", "wifi no-hardware=1 disabled=1 disconnected=1 controls-failed=3 unauthorized=7 oneway=4 duplicate=1 limit=1 release=1 malformed=1 passed");
        } catch (Exception e) { Log.e("ContainerHome", "wifi check failed", e); }
        finally {
            if (wifi != null) for (IBinder token : tokens) {
                try { wifi(wifi, 0x76, p -> p.writeStrongBinder(token), VOID, 0); }
                catch (Exception ignored) { }
            }
        }
    }
}
