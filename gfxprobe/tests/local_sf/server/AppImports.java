package io.androidcontainer.server;

import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.SystemClock;
import java.io.File;
import java.io.FileInputStream;
import java.io.OutputStream;
import java.io.PrintWriter;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.security.MessageDigest;

/** Install only APKs already copied into the private guest import directory. */
final class AppImports {
    private static byte[] digest(File file) throws Exception {
        MessageDigest hash = MessageDigest.getInstance("SHA-256");
        try (FileInputStream in = new FileInputStream(file)) {
            byte[] block = new byte[65536];
            for (int n; (n = in.read(block)) != -1;) hash.update(block, 0, n);
        }
        return hash.digest();
    }

    static void launch(Context context) throws Exception {
        File target = new File("/data/launch-package");
        if (!target.isFile()) return;
        String name = new String(Files.readAllBytes(target.toPath()), java.nio.charset.StandardCharsets.US_ASCII);
        if (!name.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z0-9_]+)+"))
            throw new IllegalArgumentException("Invalid launch package");
        Intent intent = context.getPackageManager().getLaunchIntentForPackage(name);
        if (intent == null) throw new IllegalStateException("No launcher for " + name);
        File url = new File("/data/launch-url");
        if (url.isFile()) {
            String value = new String(Files.readAllBytes(url.toPath()), java.nio.charset.StandardCharsets.UTF_8);
            Uri uri = Uri.parse(value);
            if (value.length() > 8192 ||
                    !("http".equals(uri.getScheme()) || "https".equals(uri.getScheme())) ||
                    uri.getHost() == null || uri.getHost().isEmpty() || uri.getUserInfo() != null)
                throw new IllegalArgumentException("Invalid browser URL");
            // Retain the explicit PMS launcher component: a URL cannot redirect
            // startup to a different guest package or any host application.
            intent.setAction(Intent.ACTION_VIEW).setData(uri);
        }
        context.startActivity(intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        System.err.println("ContainerApps: launch package=" + name);
    }

    static void install(Context context) throws Exception {
        File[] apks = new File("/data/import").listFiles((dir, name) -> name.endsWith(".apk"));
        if (apks == null || apks.length == 0) return;
        Arrays.sort(apks);
        PackageInstaller installer = context.getPackageManager().getPackageInstaller();
        try (PrintWriter journal = new PrintWriter("/data/imports.log")) {
            for (File apk : apks) {
                long checking = SystemClock.uptimeMillis();
                PackageInfo info = context.getPackageManager().getPackageArchiveInfo(apk.getPath(), 0);
                if (info == null) throw new IllegalArgumentException("Invalid import: " + apk.getName());
                long parsed = SystemClock.uptimeMillis();
                try {
                    PackageInfo current = context.getPackageManager().getPackageInfo(info.packageName, 0);
                    File installed = new File(current.applicationInfo.sourceDir);
                    if (installed.length() == apk.length() && Arrays.equals(digest(installed), digest(apk))) {
                        journal.println("retained=" + info.packageName + " path=" + installed
                                + " uid=" + current.applicationInfo.uid);
                        journal.flush();
                        System.err.println("ContainerApps: retained package=" + info.packageName
                                + " archiveMs=" + (parsed - checking)
                                + " compareMs=" + (SystemClock.uptimeMillis() - parsed));
                        continue;
                    }
                } catch (PackageManager.NameNotFoundException absent) {
                    // Changed or new APKs still go through the real signed install path.
                }
                PackageInstaller.SessionParams params = new PackageInstaller.SessionParams(
                        PackageInstaller.SessionParams.MODE_FULL_INSTALL);
                params.setAppPackageName(info.packageName);
                params.setSize(apk.length());
                params.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED);
                int id = installer.createSession(params);
                String action = "io.androidcontainer.server.INSTALL_" + id;
                CountDownLatch finished = new CountDownLatch(1);
                int[] status = {PackageInstaller.STATUS_FAILURE};
                BroadcastReceiver receiver = new BroadcastReceiver() {
                    @Override public void onReceive(Context ignored, Intent result) {
                        status[0] = result.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
                        journal.println("package=" + info.packageName + " session=" + id + " status=" + status[0]
                                + " message=" + result.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
                        journal.flush();
                        finished.countDown();
                    }
                };
                context.registerReceiver(receiver, new IntentFilter(action), Context.RECEIVER_NOT_EXPORTED);
                PendingIntent callback = PendingIntent.getBroadcast(context, id,
                        new Intent(action).setPackage(context.getPackageName()), PendingIntent.FLAG_MUTABLE);
                try (PackageInstaller.Session session = installer.openSession(id)) {
                    try (FileInputStream in = new FileInputStream(apk);
                         OutputStream out = session.openWrite("base.apk", 0, apk.length())) {
                        byte[] block = new byte[65536];
                        for (int n; (n = in.read(block)) != -1;) out.write(block, 0, n);
                        session.fsync(out);
                    }
                    session.commit(callback.getIntentSender());
                    if (!finished.await(60, TimeUnit.SECONDS)) throw new IllegalStateException("Install timed out: " + info.packageName);
                    if (status[0] != PackageInstaller.STATUS_SUCCESS) throw new IllegalStateException("Install failed: " + info.packageName);
                    PackageInfo installed = context.getPackageManager().getPackageInfo(info.packageName, 0);
                    journal.println("installed=" + info.packageName + " path=" + installed.applicationInfo.sourceDir
                            + " uid=" + installed.applicationInfo.uid);
                    journal.flush();
                } finally {
                    callback.cancel();
                    context.unregisterReceiver(receiver);
                }
            }
        }
    }
}
