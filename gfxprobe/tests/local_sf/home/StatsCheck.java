// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.content.Context;
import android.net.TrafficStats;
import android.os.BadParcelableException;
import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.util.Log;

/** Real app-to-SystemServer accounting ABI checks; does not touch host networking. */
final class StatsCheck {
    private interface Payload { void write(Parcel data); }

    // Expected: 1 security, 2 unsupported, 3 malformed, 4 successful void.
    private static void call(IBinder service, int code, Payload payload, int expected) throws Exception {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken("android.net.INetworkStatsService"); payload.write(data);
            if (!service.transact(code, data, reply, 0)) throw new IllegalStateException("Unknown statistics call");
            try { reply.readException(); }
            catch (SecurityException e) { if (expected == 1) return; throw e; }
            catch (UnsupportedOperationException e) { if (expected == 2) return; throw e; }
            catch (IllegalArgumentException | BadParcelableException e) { if (expected == 3) return; throw e; }
            if (expected != 4 || reply.dataAvail() != 0)
                throw new IllegalStateException("Unexpected statistics reply");
        } finally { data.recycle(); reply.recycle(); }
    }

    static void run(Context context) {
        try {
            int uid = android.os.Process.myUid();
            long[] unavailable = {
                TrafficStats.getUidRxBytes(uid), TrafficStats.getUidTxBytes(uid),
                TrafficStats.getUidRxPackets(uid), TrafficStats.getUidTxPackets(uid),
                TrafficStats.getUidRxBytes(1000), TrafficStats.getUidTxBytes(1000),
                TrafficStats.getUidRxPackets(1000), TrafficStats.getUidTxPackets(1000),
                TrafficStats.getTotalRxBytes(), TrafficStats.getTotalTxBytes(),
                TrafficStats.getTotalRxPackets(), TrafficStats.getTotalTxPackets(),
                TrafficStats.getRxBytes("lo"), TrafficStats.getTxBytes("lo"),
                TrafficStats.getRxPackets("lo"), TrafficStats.getTxPackets("lo"),
            };
            for (long value : unavailable) if (value != TrafficStats.UNSUPPORTED)
                throw new IllegalStateException("Unavailable counter was reported as measured: " + value);
            IBinder service = (IBinder)Class.forName("android.os.ServiceManager")
                    .getMethod("checkService", String.class).invoke(null, "netstats");
            if (service == null) throw new IllegalStateException("Missing statistics endpoint");
            // IDs are checked against the pinned public QPR3 Stub during packing.
            call(service, 1, p -> {}, 1);
            call(service, 3, p -> p.writeInt(1000), 1);
            call(service, 4, p -> p.writeInt(1), 1);
            call(service, 6, p -> { p.writeInt(1000); p.writeInt(7); p.writeInt(1); }, 1);
            call(service, 7, p -> { p.writeInt(-1); p.writeInt(-1); p.writeString(null); p.writeInt(-1); }, 1);
            call(service, 8, p -> {}, 1);
            call(service, 10, p -> p.writeInt(0), 1);
            call(service, 14, p -> { p.writeString("guest-test"); p.writeStrongBinder(null); }, 1);
            call(service, 15, p -> { p.writeInt(1000); p.writeInt(0); }, 1);
            call(service, 16, p -> p.writeLong(65536), 1);
            call(service, 17, p -> { p.writeString("guest-test"); p.writeLong(0); p.writeLong(1); }, 1);
            call(service, 2, p -> { p.writeInt(0); p.writeString("not.the.callers.package"); }, 1);
            call(service, 3, p -> p.writeInt(uid), 2);
            call(service, 6, p -> { p.writeInt(uid); p.writeInt(7); p.writeInt(1); }, 2);
            call(service, 2, p -> { p.writeInt(0); p.writeString(context.getPackageName()); }, 2);
            call(service, 6, p -> { p.writeInt(uid); p.writeInt(7); p.writeInt(0); }, 4);
            call(service, 11, p -> { p.writeInt(uid); p.writeInt(99); }, 3);
            call(service, 13, p -> { p.writeInt(0); p.writeInt(999); }, 3);
            call(service, 9, p -> { p.writeString(context.getPackageName()); p.writeInt(0);
                p.writeStrongBinder(new Binder()); }, 3);
            Log.i("ContainerHome", "network stats unavailable=16 unauthorized=12 unsupported=3 malformed=3 no-change=1 passed");
        } catch (Exception e) { Log.e("ContainerHome", "network stats check failed", e); }
    }
}
