// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.server;

import android.content.Context;
import android.net.TrafficStats;
import android.os.Binder;
import java.lang.reflect.Array;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Set;

/** Honest accounting capabilities for a shared-Linux-UID guest.
 * No host totals are attributed to individual guest UIDs. Missing counters
 * return UNSUPPORTED; history/provider requests never manufacture zero usage.
 */
public final class StatsControl {
    private final Context context;
    private final Set<String> notices = new HashSet<>();

    public StatsControl(Context context) {
        if (context == null || Binder.getCallingUid() != 1000)
            throw new SecurityException("Guest system context required");
        this.context = context;
        System.err.println("ContainerStats: public-aidl=17 counters=unsupported history=0 host-controls=0");
    }

    private void history() {
        context.enforceCallingOrSelfPermission("android.permission.READ_NETWORK_USAGE_HISTORY", "Guest usage history");
    }

    private static void admin() {
        // No provider delegation or accounting namespace exists in this profile.
        if (Binder.getCallingUid() != 1000) throw new SecurityException("Guest system statistics identity required");
    }

    private static int uid(Object value) {
        int uid = (Integer)value;
        if (uid < 0 || uid >= 100000) throw new IllegalArgumentException("Only guest user0 UIDs supported");
        return uid;
    }

    private static void own(int uid) {
        if (uid != Binder.getCallingUid() && Binder.getCallingUid() != 1000)
            throw new SecurityException("Cannot operate on another guest UID");
    }

    private static void type(Object value) {
        int type = (Integer)value;
        if (type < 0 || type > 5) throw new IllegalArgumentException("Invalid statistics type");
    }

    private void packageName(Object value) {
        String[] packages = context.getPackageManager().getPackagesForUid(Binder.getCallingUid());
        if (packages == null || !Arrays.asList(packages).contains(value))
            throw new SecurityException("Package does not belong to calling guest UID");
    }

    private void advisory(String name) {
        if (notices.add(name)) System.err.println("ContainerStats: advisory=" + name + " accounting=0");
    }

    public synchronized Object call(String method, Object[] a) {
        switch (method) {
            case "getUidStats":
                uid(a[0]); type(a[1]);
                // Public TrafficStats also uses -1 for other UIDs. Do not
                // turn its documented unavailable result into an exception.
                return (long)TrafficStats.UNSUPPORTED;
            case "getTotalStats":
                type(a[0]); return (long)TrafficStats.UNSUPPORTED;
            case "getIfaceStats":
                if (!(a[0] instanceof String) || ((String)a[0]).isEmpty() || ((String)a[0]).length() > 64)
                    throw new IllegalArgumentException("Missing or invalid statistics interface");
                type(a[1]); return (long)TrafficStats.UNSUPPORTED;
            case "getMobileIfaces":
                // Guest-owned accounting inventory only; never enumerate the
                // phone's interfaces. Public mobile helpers sum an empty list.
                return new String[0];
            case "getDataLayerSnapshotForUid":
                own(uid(a[0])); break;
            case "getUidStatsForTransport":
                admin();
                if ((Integer)a[0] < 0 || (Integer)a[0] > 8)
                    throw new IllegalArgumentException("Invalid statistics transport");
                break;
            case "openSession":
                history(); break;
            case "openSessionForUsageStats":
                packageName(a[1]);
                if ((Integer)a[0] < 0 || ((Integer)a[0] & ~7) != 0)
                    throw new IllegalArgumentException("Invalid statistics session flags");
                break;
            case "incrementOperationCount":
                own(uid(a[0]));
                if ((Integer)a[2] < 0) throw new IllegalArgumentException("Negative operation count");
                if ((Integer)a[2] == 0) return null; // No counter changes are required.
                break;
            case "noteUidForeground":
                admin(); uid(a[0]); advisory("uid-foreground"); return null;
            case "notifyNetworkStatus":
                admin();
                for (int i : new int[]{0, 1, 3})
                    if (a[i] != null && Array.getLength(a[i]) > 256)
                        throw new IllegalArgumentException("Too many statistics network records");
                advisory("network-status"); return null;
            case "forceUpdate":
                history(); break;
            case "registerUsageCallback":
                packageName(a[0]);
                if (a[1] == null || a[2] == null) throw new IllegalArgumentException("Missing usage callback request");
                break;
            case "unregisterUsageRequest":
            case "registerNetworkStatsProvider":
            case "advisePersistThreshold":
            case "setStatsProviderWarningAndLimitAsync":
                admin(); break;
            default:
                throw new IllegalArgumentException("Unknown public statistics operation: " + method);
        }
        throw new UnsupportedOperationException("Guest per-UID accounting/history backend unavailable: " + method);
    }
}
