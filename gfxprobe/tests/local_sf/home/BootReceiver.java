package io.androidcontainer.home;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.util.Log;

/** Observes the framework broadcast; never sets boot properties. */
public final class BootReceiver extends BroadcastReceiver {
    @Override public void onReceive(Context context, Intent intent) {
        Log.i("ContainerHome", "received " + intent.getAction());
    }
}
