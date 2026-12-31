// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.content.Context;
import android.os.*;
import android.util.Log;
import java.util.ArrayList;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.Semaphore;
import java.util.concurrent.TimeUnit;

/** Independent guest-app checks of real oneway results and callback lifecycle. */
final class TetheringCheck {
    private interface Payload { void write(Parcel data); }

    private static void call(IBinder service, int code, Payload payload) throws Exception {
        Parcel data = Parcel.obtain();
        try {
            data.writeInterfaceToken("android.net.ITetheringConnector"); payload.write(data);
            if (!service.transact(code, data, null, IBinder.FLAG_ONEWAY))
                throw new IllegalStateException("Unknown tethering call");
        } finally { data.recycle(); }
    }

    private static final class Result extends Binder {
        final CountDownLatch ready = new CountDownLatch(1);
        volatile int value = -1;
        @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) {
            if (code != 1) return false;
            data.enforceInterface("android.net.IIntResultListener"); value = data.readInt();
            ready.countDown(); return true;
        }
        void expect(int expected) throws Exception {
            if (!ready.await(4, TimeUnit.SECONDS) || value != expected)
                throw new IllegalStateException("Tethering result " + value + " expected " + expected);
        }
    }

    private static void integer(Parcel p, int expected) {
        if (p.readInt() != expected) throw new IllegalStateException("Unexpected tethering parcel value");
    }

    private static int object(Parcel p) {
        integer(p, 1); // writeTypedObject presence marker
        int start = p.dataPosition(), size = p.readInt();
        if (size < 4 || size > p.dataSize() - start) throw new IllegalStateException("Tethering parcel size");
        return start + size;
    }

    private static void end(Parcel p, int end) {
        if (p.dataPosition() != end) throw new IllegalStateException("Tethering parcel boundary");
    }

    private static void initial(Parcel p) {
        // Decode the fixed public QPR3 stable-AIDL wire schema directly; the
        // hidden parcel CREATOR is deliberately inaccessible to ordinary apps.
        int eventEnd = object(p);
        if (p.readLong() != 0) throw new IllegalStateException("Guest advertised supported types");
        integer(p, 0); // upstream Network absent
        int configEnd = object(p);
        integer(p, -1); // no subscription
        for (int i = 0; i < 9; i++) integer(p, 0); // regex arrays, DUN, automatic, upstreams, DHCP, DNS, legacy
        integer(p, 0); // provisioning app array
        if (!"".equals(p.readString())) throw new IllegalStateException("Provisioning application advertised");
        integer(p, 0); // provisioning period
        end(p, configEnd);
        int statesEnd = object(p);
        for (int i = 0; i < 5; i++) integer(p, 0); // four interface arrays + error array
        end(p, statesEnd);
        integer(p, 0); // tethered clients empty
        integer(p, 0); // offload stopped
        end(p, eventEnd); end(p, p.dataSize());
    }

    private static final class Event extends Binder {
        final Semaphore ready = new Semaphore(0);
        volatile int status = -1;
        volatile String error;
        @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) {
            if (code != 1 && code != 2) return false;
            try {
                data.enforceInterface("android.net.ITetheringEventCallback");
                if (code == 2) status = data.readInt();
                else {
                    initial(data);
                    status = 0;
                }
            } catch (Exception e) { error = e.toString(); }
            finally { ready.release(); }
            return true;
        }
        int await() throws Exception {
            if (!ready.tryAcquire(4, TimeUnit.SECONDS) || error != null)
                throw new IllegalStateException("Tethering event " + error);
            return status;
        }
        void expect(int expected) throws Exception {
            if (await() != expected) throw new IllegalStateException("Tethering event status " + status);
        }
    }

    private static void pkg(Parcel p, String name) { p.writeString(name); p.writeString(null); }
    private static void event(IBinder service, int code, Event event, String pkg) throws Exception {
        call(service, code, p -> { p.writeStrongBinder(event); p.writeString(pkg); });
    }

    static void run(Context context) {
        ArrayList<Event> watches = new ArrayList<>();
        IBinder service = null;
        try {
            service = (IBinder)Class.forName("android.os.ServiceManager")
                    .getMethod("checkService", String.class).invoke(null, "tethering");
            if (service == null) throw new IllegalStateException("Missing guest tethering");
            String name = context.getPackageName();
            Result support = new Result();
            call(service, 9, p -> { pkg(p, name); p.writeStrongBinder(support); }); support.expect(3);
            Result spoof = new Result();
            call(service, 9, p -> { pkg(p, "android"); p.writeStrongBinder(spoof); }); spoof.expect(15);
            Event denied = new Event(); event(service, 7, denied, "android"); denied.expect(15);
            Event repeated = new Event();
            event(service, 7, repeated, name); repeated.expect(0);
            event(service, 7, repeated, name); repeated.expect(0);
            event(service, 8, repeated, name);
            for (int code : new int[]{1, 2, 3, 4, 5, 10, 11}) {
                Result result = new Result();
                call(service, code, p -> {
                    switch (code) {
                        case 1: case 2: p.writeString("guest0"); pkg(p, name); break;
                        case 3: p.writeInt(1); pkg(p, name); break;
                        case 4: p.writeInt(0); pkg(p, name); break;
                        case 5: p.writeInt(0); pkg(p, name); break;
                        case 10: pkg(p, name); break;
                        case 11: p.writeInt(1); break;
                    }
                    p.writeStrongBinder(result);
                });
                result.expect(14);
            }
            CountDownLatch entitlement = new CountDownLatch(1);
            int[] entitlementResult = {-1};
            ResultReceiver receiver = new ResultReceiver(new Handler(Looper.getMainLooper())) {
                @Override protected void onReceiveResult(int code, Bundle data) {
                    entitlementResult[0] = code; entitlement.countDown();
                }
            };
            call(service, 6, p -> { p.writeInt(0); p.writeTypedObject(receiver, 0); p.writeInt(0); pkg(p, name); });
            if (!entitlement.await(4, TimeUnit.SECONDS) || entitlementResult[0] != 14)
                throw new IllegalStateException("Entitlement permission callback missing");
            // Fill the bounded map and then release it. Re-registration must
            // succeed after release; duplicate registration must not consume slots.
            boolean limited = false;
            for (int i = 0; i <= 16; i++) {
                Event e = new Event(); event(service, 7, e, name);
                int status = e.await();
                if (status == 5) { limited = true; break; }
                if (status != 0) throw new IllegalStateException("Unexpected callback capacity result " + status);
                watches.add(e);
            }
            if (!limited || watches.isEmpty()) throw new IllegalStateException("Callback limit missing");
            for (Event e : watches) event(service, 8, e, name);
            watches.clear();
            Event restored = new Event(); event(service, 7, restored, name); restored.expect(0);
            event(service, 8, restored, name);
            Log.i("ContainerHome", "tethering unsupported=1 unauthorized=10 initial=empty duplicate=1 limit=1 release=1 oneway passed");
        } catch (Exception e) { Log.e("ContainerHome", "tethering check failed", e); }
        finally {
            if (service != null) for (Event e : watches) {
                try { event(service, 8, e, context.getPackageName()); } catch (Exception ignored) { }
            }
        }
    }
}
