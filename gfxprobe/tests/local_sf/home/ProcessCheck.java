// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.IBinder;
import android.os.Parcel;
import android.os.Process;
import android.util.Log;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Separate-process Binder identity, death and rebind through the real AMS. */
final class ProcessCheck {
    private static final class Bound implements ServiceConnection, AutoCloseable {
        final Context context;
        final CountDownLatch ready = new CountDownLatch(1);
        final CountDownLatch died = new CountDownLatch(1);
        volatile IBinder binder;
        boolean registered;

        Bound(Context context, Class<?> type) {
            this.context = context;
            registered = context.bindService(new Intent(context, type), this, Context.BIND_AUTO_CREATE);
            if (!registered) throw new IllegalStateException("Process service binding rejected");
        }
        @Override public void onServiceConnected(ComponentName name, IBinder service) {
            binder = service; ready.countDown();
        }
        @Override public void onServiceDisconnected(ComponentName name) { died.countDown(); }
        @Override public void onNullBinding(ComponentName name) { ready.countDown(); }
        IBinder await() throws Exception {
            if (!ready.await(8, TimeUnit.SECONDS) || binder == null)
                throw new IllegalStateException("Process service not connected");
            return binder;
        }
        @Override public void close() {
            if (registered) { registered = false; context.unbindService(this); }
        }
    }

    private static int[] request(IBinder binder, int code) throws Exception {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            data.writeInterfaceToken(ProcessCheckService.DESCRIPTOR);
            if (!binder.transact(code, data, reply, 0)) throw new IllegalStateException("Unknown process call");
            reply.readException();
            if (code == 2) return null;
            int[] result = {reply.readInt(), reply.readInt(), reply.readInt(), reply.readInt()};
            if (reply.dataAvail() != 0) throw new IllegalStateException("Trailing identity result");
            return result;
        } finally { data.recycle(); reply.recycle(); }
    }

    private static int[] child(Context context, Class<?> type, boolean isolated) throws Exception {
        int previous = 0, linux = -1, guest = -1;
        for (int attempt = 0; attempt < 2; attempt++) {
            try (Bound bound = new Bound(context, type)) {
                IBinder binder = bound.await();
                int[] id = request(binder, 1);
                if ((isolated ? id[0] < 99000 || id[0] > 99999 : id[0] != Process.myUid()) ||
                        id[1] <= 0 || id[1] == Process.myPid() || id[1] == previous ||
                        id[2] != Process.myUid() || id[3] < 10000)
                    throw new IllegalStateException("Invalid process identity " + java.util.Arrays.toString(id));
                if (attempt != 0 && id[3] != linux) throw new IllegalStateException("Linux UID changed");
                previous = id[1]; linux = id[3]; guest = id[0];
                CountDownLatch dead = new CountDownLatch(1);
                binder.linkToDeath(dead::countDown, 0);
                request(binder, 2);
                if (!dead.await(5, TimeUnit.SECONDS) || !bound.died.await(5, TimeUnit.SECONDS))
                    throw new IllegalStateException("Process death not delivered");
            }
        }
        return new int[]{guest, linux};
    }

    static void run(Context context) {
        try {
            context = context.getApplicationContext();
            int[] ordinary = child(context, ProcessCheckService.class, false);
            int[] isolated = child(context, IsolatedCheckService.class, true);
            if (ordinary[1] != isolated[1]) throw new IllegalStateException("Guest Linux UID differs");
            Log.i("ContainerHome", "process normal+isolated=2 identity=4 death=4 rebind=2 linux-shared=1 passed");
        } catch (Exception e) { Log.e("ContainerHome", "process check failed", e); }
    }
}
