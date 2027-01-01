package io.androidcontainer.home;

import android.app.Activity;
import android.content.Intent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.IntentFilter;
import android.content.pm.ResolveInfo;
import android.graphics.Color;
import android.os.Bundle;
import android.os.Process;
import android.util.Log;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.List;

/** A guest HOME selected and launched by the real Android system services. */
public final class HomeActivity extends Activity {
    private boolean drawn;
    private boolean webViewCheckStarted;
    private LinearLayout applications;
    private final BroadcastReceiver packages = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) { showApps(); }
    };
    private final BroadcastReceiver unlocked = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            if (getSystemService(android.os.UserManager.class).isUserUnlocked()) {
                Log.i("ContainerHome", "refresh=user-unlocked");
                showApps();
            }
        }
    };

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        createPage();
        IntentFilter changes = new IntentFilter(Intent.ACTION_PACKAGE_ADDED);
        changes.addAction(Intent.ACTION_PACKAGE_REMOVED);
        changes.addDataScheme("package");
        registerReceiver(packages, changes);
        // HOME can be created before credential-encrypted apps are visible.
        // Retained packages emit no install broadcast on the next cold start.
        // Unlock carries no package: URI, so it needs its own filter.
        registerReceiver(unlocked, new IntentFilter(Intent.ACTION_USER_UNLOCKED));
    }

    private void createPage() {
        LinearLayout entries = new LinearLayout(this);
        entries.setOrientation(LinearLayout.VERTICAL);
        entries.setPadding(24, 48, 24, 24);
        entries.setBackgroundColor(Color.rgb(16, 27, 43));
        TextView title = new TextView(this);
        title.setText("Android Container\nGuest applications");
        title.setTextSize(26);
        title.setTextColor(Color.WHITE);
        entries.addView(title);
        applications = new LinearLayout(this);
        applications.setOrientation(LinearLayout.VERTICAL);
        entries.addView(applications);
        ScrollView page = new ScrollView(this);
        page.setFillViewport(true);
        page.addView(entries);
        setContentView(page);
        if (new java.io.File("/data/check-webview").isFile()) {
            // This longer UI regression tests an awake guest window. The
            // flag goes only to guest WMS/PowerManager, never to the host UI.
            page.setKeepScreenOn(true);
            if (!webViewCheckStarted) {
                webViewCheckStarted = true;
                page.post(() -> WebViewCheck.start(this, entries));
            }
        }
        page.getViewTreeObserver().addOnDrawListener(() -> {
            if (!drawn) {
                drawn = true;
                Log.i("ContainerHome", "first draw " + page.getWidth() + "x" + page.getHeight());
            }
        });
    }

    private void showApps() {
        // Keep the page and any opt-in WebView attached across app refreshes.
        applications.removeAllViews();
        List<ResolveInfo> apps = getPackageManager().queryIntentActivities(
                new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER), 0);
        apps.sort(java.util.Comparator.comparing(app -> app.activityInfo.packageName));
        int index = 0;
        for (ResolveInfo app : apps) {
            Log.i("ContainerHome", "entry=" + index++ + " package=" + app.activityInfo.packageName);
            Button button = new Button(this);
            button.setAllCaps(false);
            button.setText(app.loadLabel(getPackageManager()));
            button.setOnClickListener(view -> {
                Intent launch = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
                        .setClassName(app.activityInfo.packageName, app.activityInfo.name)
                        .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED);
                startActivity(launch);
            });
            applications.addView(button);
        }
        Log.i("ContainerHome", "created pid=" + Process.myPid() + " uid=" + Process.myUid()
                + " launchable=" + apps.size());
    }

    @Override protected void onDestroy() {
        unregisterReceiver(unlocked);
        unregisterReceiver(packages);
        super.onDestroy();
    }

    @Override protected void onResume() {
        super.onResume();
        showApps();
        Log.i("ContainerHome", "resumed");
    }
}
