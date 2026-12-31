// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.content.Context;
import android.os.Binder;

/** Standard scanner Binder; no Messenger endpoint or scanning engine exists. */
public final class WifiScannerControl {
    private final Context context;
    public WifiScannerControl(Context context) {
        if (context == null || Binder.getCallingUid() != 1000)
            throw new SecurityException("Guest system context required");
        this.context = context;
        System.err.println("ContainerWifiScanner: public-aidl=3 scanning=absent messenger=unsupported");
    }
    public Object call(String method, Object[] args) {
        context.enforceCallingOrSelfPermission("android.permission.ACCESS_WIFI_STATE", "Guest scanner state");
        if (method.equals("isScanning")) return false;
        context.enforceCallingOrSelfPermission("android.permission.LOCATION_HARDWARE", "Guest Wi-Fi scanning");
        throw new UnsupportedOperationException("Guest scanning engine unavailable: " + method);
    }
}
