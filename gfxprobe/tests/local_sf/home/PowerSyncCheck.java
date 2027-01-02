// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.content.ContentResolver;
import android.content.Context;
import android.content.SyncAdapterType;
import android.os.BatteryManager;
import android.os.IBinder;
import android.os.PowerManager;
import android.util.Log;

/** App-process smoke of the three public service families, requested explicitly. */
final class PowerSyncCheck {
    static void run(Context context) {
        try {
            String[][] endpoints = {{"deviceidle", "android.os.IDeviceIdleController"},
                    {"batterystats", "com.android.internal.app.IBatteryStats"},
                    {"content", "android.content.IContentService"}};
            for (String[] endpoint : endpoints) {
                IBinder service = (IBinder) Class.forName("android.os.ServiceManager")
                        .getMethod("checkService", String.class).invoke(null, endpoint[0]);
                if (service == null || !endpoint[1].equals(service.getInterfaceDescriptor()))
                    throw new IllegalStateException("Missing public endpoint: " + endpoint[0]);
            }
            boolean allowed = context.getSystemService(PowerManager.class)
                    .isIgnoringBatteryOptimizations(context.getPackageName());
            boolean charging = context.getSystemService(BatteryManager.class).isCharging();
            SyncAdapterType[] adapters = ContentResolver.getSyncAdapterTypes();
            if (adapters == null) throw new IllegalStateException("Missing sync adapter list");
            for (SyncAdapterType adapter : adapters)
                if (adapter == null || adapter.authority == null || adapter.accountType == null)
                    throw new IllegalStateException("Invalid sync adapter");
            Log.i("ContainerHome", "power-sync idle-query=1 battery-query=1 sync-query=1 passed" +
                    " allowlisted=" + allowed + " charging=" + charging + " adapters=" + adapters.length);
        } catch (Exception e) {
            Log.e("ContainerHome", "power-sync check failed", e);
        }
    }
}
