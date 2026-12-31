// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.app.Service;
import android.content.Intent;
import android.os.Binder;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Parcel;
import android.os.Process;
import java.io.BufferedReader;
import java.io.FileReader;

/** Runner-only child used to exercise public AMS binding and real process death. */
public class ProcessCheckService extends Service {
    static final String DESCRIPTOR = "io.androidcontainer.home.ProcessCheck";
    private final Binder endpoint = new Binder() {
        @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) {
            if (code != 1 && code != 2) return false;
            data.enforceInterface(DESCRIPTOR);
            if (data.dataAvail() != 0) throw new IllegalArgumentException("Trailing process payload");
            int caller = Binder.getCallingUid();
            if (code == 2) {
                reply.writeNoException();
                // End this test child only, after its synchronous reply is sent.
                new Handler(Looper.getMainLooper()).postDelayed(
                        () -> Process.killProcess(Process.myPid()), 150);
                return true;
            }
            int linuxUid = -1;
            try (BufferedReader status = new BufferedReader(new FileReader("/proc/self/status"))) {
                for (String line; (line = status.readLine()) != null; )
                    if (line.startsWith("Uid:")) linuxUid = Integer.parseInt(line.split("\\s+")[1]);
            } catch (Exception e) { throw new IllegalStateException(e); }
            reply.writeNoException();
            reply.writeInt(Process.myUid()); reply.writeInt(Process.myPid());
            reply.writeInt(caller); reply.writeInt(linuxUid);
            return true;
        }
    };

    @Override public IBinder onBind(Intent intent) { return endpoint; }
}
