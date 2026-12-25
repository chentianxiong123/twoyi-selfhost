package com.twoyi.sandboxprobe;

import android.app.Activity;
import android.content.res.AssetManager;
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
    private static native String runShim(String rootPath, String reportPath);
    private static native String runShimExec(String rootPath, String reportPath);
    private static native String runShimExecTrap(String rootPath, String reportPath);
    private static native String runShimExecDynamic(String rootPath, String reportPath);
    private static native String runShimScript(String rootPath, String scriptPath, String outDir);

    private String guestRoot = null;

    private synchronized String ensureGuestRoot() {
        if (guestRoot != null) return guestRoot;
        java.io.File root = new java.io.File(getFilesDir(), "guest13-min");
        try {
            copyAssetDir("guest13-flat", root);
            guestRoot = root.getAbsolutePath();
            android.util.Log.i("SHIM", "guest root at " + guestRoot);
            return guestRoot;
        } catch (java.io.IOException e) {
            android.util.Log.e("SHIM", "extract failed", e);
            return null;
        }
    }

    private void copyAssetDir(String assetPath, java.io.File dest) throws java.io.IOException {
        AssetManager am = getAssets();
        String[] names = am.list(assetPath);
        if (names != null && names.length > 0) {
            dest.mkdirs();
            for (String name : names) copyAssetDir(assetPath + "/" + name, new java.io.File(dest, name));
        } else {
            java.io.InputStream in = am.open(assetPath);
            java.io.FileOutputStream out = new java.io.FileOutputStream(dest);
            byte[] buf = new byte[1 << 16];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            out.close();
            in.close();
            dest.setReadable(true, false);
            if (assetPath.startsWith("guest13-flat/system/bin/")) {
                dest.setExecutable(true, false);
            }
        }
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        String stScript = getIntent().getStringExtra("selftest_script");
        if (stScript != null) {
            String stRoot = getIntent().getStringExtra("selftest_root");
            if (stRoot == null) stRoot = new java.io.File(getFilesDir(), "rt").getAbsolutePath();
            String res = runShimScript(stRoot, stScript, getFilesDir().getAbsolutePath());
            writeText("selftest_result.txt", res);
            try (java.io.FileOutputStream out =
                         new java.io.FileOutputStream(new java.io.File(getFilesDir(), "selftest_done"))) {
                out.write("done\n".getBytes("UTF-8"));
            } catch (Exception ignored) { }
            TextView view = new TextView(this);
            view.setText(res.length() > 6000 ? res.substring(0, 6000) : res);
            setContentView(view);
            return;
        }
        String shim;
        String shimExec;
        String shimExecTrap;
        String shimExecDynamic;
        String root = ensureGuestRoot();
        if (root == null) {
            shim = "SHIM FAIL asset extract failed";
            shimExec = "SHIM EXEC FAIL asset extract failed";
            shimExecTrap = "SHIM EXEC TRAP FAIL asset extract failed";
            shimExecDynamic = "SHIM EXEC DYNAMIC FAIL asset extract failed";
        } else {
            shim = runShim(root, getFilesDir().getAbsolutePath() + "/shim_report.txt");
            shimExec = runShimExec(root,
                    getFilesDir().getAbsolutePath() + "/shim_exec_report.txt");
            shimExecTrap = runShimExecTrap(root,
                    getFilesDir().getAbsolutePath() + "/shim_exec_trap_report.txt");
            shimExecDynamic = runShimExecDynamic(root,
                    getFilesDir().getAbsolutePath() + "/shim_exec_dynamic_report.txt");
        }
        writeText("shim_probe_report.txt", shim);
        writeText("shim_exec_probe_report.txt", shimExec);
        writeText("shim_exec_trap_probe_report.txt", shimExecTrap);
        writeText("shim_exec_dynamic_probe_report.txt", shimExecDynamic);
        if (getIntent().getBooleanExtra("shim_only", false)) {
            TextView view = new TextView(this);
            view.setText("Shim UID " + Process.myUid() + "\n" + shim.substring(shim.lastIndexOf('\n') + 1)
                    + "\n" + shimExec.substring(shimExec.lastIndexOf('\n') + 1)
                    + "\n" + shimExecTrap.substring(shimExecTrap.lastIndexOf('\n') + 1)
                    + "\n" + shimExecDynamic.substring(shimExecDynamic.lastIndexOf('\n') + 1));
            setContentView(view);
            return;
        }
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
                + shim + "\n\n" + shimExec + "\n\n" + shimExecTrap + "\n\n"
                + shimExecDynamic + "\n\n" + probe + "\n\n"
                + syscall + "\n\n" + exec + "\n\n" + notif;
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
