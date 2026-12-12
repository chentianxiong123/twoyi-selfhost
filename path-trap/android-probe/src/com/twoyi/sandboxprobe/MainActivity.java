package com.twoyi.sandboxprobe;

import android.app.Activity;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;
import android.widget.TextView;

public final class MainActivity extends Activity {
    static { System.loadLibrary("pathtrap_probe"); }
    private static native String runProbe(String rootPath);
    private static native String runUserNotifProbe(String reportPath);

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        String result = "Android API " + Build.VERSION.SDK_INT
                + " / target " + getApplicationInfo().targetSdkVersion
                + " / uid " + Process.myUid() + "\n\n"
                + runProbe(getFilesDir().getAbsolutePath()) + "\n\n"
                + runUserNotifProbe(getFilesDir().getAbsolutePath() + "/usernotif_addfd_report.txt");
        TextView view = new TextView(this);
        view.setText(result);
        view.setTextSize(16);
        view.setPadding(32, 32, 32, 32);
        setContentView(view);
    }
}
