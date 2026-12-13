package com.twoyi.sandboxprobe;

import android.app.Activity;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;
import android.widget.TextView;

public final class MainActivity extends Activity {
    static { System.loadLibrary("pathtrap_probe"); }
    private static native String runProbe(String rootPath);
    private static native String runSyscallProbe(String rootPath, String reportPath);
    private static native String runExecProbe(String rootPath, String reportPath);
    private static native String runUserNotifProbe(String reportPath);

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        String probe = runProbe(getFilesDir().getAbsolutePath());
        writeText("path_probe_report.txt", probe);
        String syscall = runSyscallProbe(getFilesDir().getAbsolutePath(),
                getFilesDir().getAbsolutePath() + "/syscall_probe_report.txt");
        String exec = runExecProbe(getFilesDir().getAbsolutePath(),
                getFilesDir().getAbsolutePath() + "/exec_probe_report.txt");
        String notif = runUserNotifProbe(getFilesDir().getAbsolutePath() + "/usernotif_addfd_report.txt");
        String result = "Android API " + Build.VERSION.SDK_INT
                + " / target " + getApplicationInfo().targetSdkVersion
                + " / uid " + Process.myUid() + "\n\n"
                + probe + "\n\n" + syscall + "\n\n" + exec + "\n\n" + notif;
        TextView view = new TextView(this);
        view.setText(result);
        view.setTextSize(16);
        view.setPadding(32, 32, 32, 32);
        setContentView(view);
    }

    private void writeText(String name, String text) {
        try (java.io.FileOutputStream out =
                     new java.io.FileOutputStream(new java.io.File(getFilesDir(), name))) {
            out.write(text.getBytes("UTF-8"));
        } catch (Exception ignored) {
            // Diagnostic helper only.
        }
    }
}
