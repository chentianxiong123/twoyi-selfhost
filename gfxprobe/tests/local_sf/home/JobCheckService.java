// SPDX-License-Identifier: Apache-2.0
package io.androidcontainer.home;

import android.app.job.JobInfo;
import android.app.job.JobParameters;
import android.app.job.JobScheduler;
import android.app.job.JobService;
import android.content.ComponentName;
import android.content.Context;
import android.net.ConnectivityManager;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.os.SystemClock;
import android.util.Log;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** One requested check: a real network job and an unavailable-network control. */
public final class JobCheckService extends JobService {
    private static final int ONLINE = 27010201, UNAVAILABLE = 27010202;
    private static final CountDownLatch completed = new CountDownLatch(1);
    private static volatile boolean validNetwork, unexpectedStart;

    @Override public boolean onStartJob(JobParameters params) {
        if (params.getJobId() == ONLINE) {
            NetworkCapabilities caps = getSystemService(ConnectivityManager.class)
                    .getNetworkCapabilities(params.getNetwork());
            validNetwork = params.getNetwork() != null && caps != null &&
                    caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET);
            completed.countDown();
        } else {
            unexpectedStart = true;
        }
        return false;
    }

    @Override public boolean onStopJob(JobParameters params) { return false; }

    static void check(Context context) {
        JobScheduler scheduler = context.getSystemService(JobScheduler.class);
        try {
            ConnectivityManager cm = context.getSystemService(ConnectivityManager.class);
            NetworkCapabilities caps = cm.getNetworkCapabilities(cm.getActiveNetwork());
            if (caps == null || caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI_AWARE))
                throw new IllegalStateException("Expected online default without Wi-Fi Aware");
            ComponentName service = new ComponentName(context, JobCheckService.class);
            JobInfo unavailable = new JobInfo.Builder(UNAVAILABLE, service)
                    .setRequiredNetwork(new NetworkRequest.Builder()
                            .addTransportType(NetworkCapabilities.TRANSPORT_WIFI_AWARE).build()).build();
            JobInfo online = new JobInfo.Builder(ONLINE, service)
                    .setRequiredNetworkType(JobInfo.NETWORK_TYPE_ANY).build();
            if (scheduler.schedule(unavailable) != JobScheduler.RESULT_SUCCESS ||
                    scheduler.schedule(online) != JobScheduler.RESULT_SUCCESS)
                throw new IllegalStateException("Network job rejected");
            if (!completed.await(15, TimeUnit.SECONDS) || !validNetwork)
                throw new IllegalStateException("Network job did not complete with a real network");
            SystemClock.sleep(1000);
            if (unexpectedStart || scheduler.getPendingJob(UNAVAILABLE) == null)
                throw new IllegalStateException("Unavailable network job was not held pending");
            Log.i("ContainerHome", "jobs online=1 network=real unavailable=pending passed");
        } catch (Exception e) {
            Log.e("ContainerHome", "jobs check failed", e);
        } finally {
            scheduler.cancel(ONLINE); scheduler.cancel(UNAVAILABLE);
        }
    }
}
