package io.androidcontainer.home;

import android.app.Activity;
import android.content.Intent;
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

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        LinearLayout entries = new LinearLayout(this);
        entries.setOrientation(LinearLayout.VERTICAL);
        entries.setPadding(24, 48, 24, 24);
        entries.setBackgroundColor(Color.rgb(16, 27, 43));
        TextView title = new TextView(this);
        title.setText("Android Container\nGuest applications");
        title.setTextSize(26);
        title.setTextColor(Color.WHITE);
        entries.addView(title);
        List<ResolveInfo> apps = getPackageManager().queryIntentActivities(
                new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER), 0);
        for (ResolveInfo app : apps) {
            Button button = new Button(this);
            button.setAllCaps(false);
            button.setText(app.loadLabel(getPackageManager()));
            button.setOnClickListener(view -> {
                Intent launch = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
                        .setClassName(app.activityInfo.packageName, app.activityInfo.name);
                startActivity(launch);
            });
            entries.addView(button);
        }
        ScrollView page = new ScrollView(this);
        page.setFillViewport(true);
        page.addView(entries);
        setContentView(page);
        page.getViewTreeObserver().addOnDrawListener(() -> {
            if (!drawn) {
                drawn = true;
                Log.i("ContainerHome", "first draw " + page.getWidth() + "x" + page.getHeight());
            }
        });
        Log.i("ContainerHome", "created pid=" + Process.myPid() + " uid=" + Process.myUid()
                + " launchable=" + apps.size());
    }

    @Override protected void onResume() {
        super.onResume();
        Log.i("ContainerHome", "resumed");
    }
}
