package io.androidcontainer.localsf;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.*;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.widget.*;
import java.io.*;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.concurrent.Executors;

/** Phone library. Only files copied into the host's private directory are launched. */
public final class HomeActivity extends Activity {
    private static final int PICK = 1;
    private static final String SAMPLE = "io.androidcontainer.calculator";
    private static final java.util.concurrent.ExecutorService imports = Executors.newSingleThreadExecutor();
    private LinearLayout list;
    private TextView status;
    private Button picker;
    private boolean importing;
    private File library;

    static PackageInfo inspect(PackageManager pm, File apk) throws IOException {
        PackageInfo p = pm.getPackageArchiveInfo(apk.getPath(),
                PackageManager.GET_SIGNING_CERTIFICATES | PackageManager.GET_ACTIVITIES);
        if (p == null || p.signingInfo == null || p.signingInfo.getApkContentsSigners().length == 0 ||
                !p.packageName.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+") ||
                p.applicationInfo == null || !p.applicationInfo.enabled || p.applicationInfo.minSdkVersion > 33 ||
                p.activities == null || p.activities.length == 0)
            throw new IOException("请选择支持 Android 13、含 Activity 的已签名单 APK");
        return p;
    }

    // The same package signed by a different developer gets a different data directory.
    static String profile(PackageInfo p) throws IOException {
        try {
            MessageDigest digest = MessageDigest.getInstance("SHA-256");
            Signature[] signers = p.signingInfo.getApkContentsSigners();
            Arrays.sort(signers, java.util.Comparator.comparing(Signature::toCharsString));
            for (Signature s : signers) digest.update(s.toByteArray());
            StringBuilder hex = new StringBuilder();
            for (byte b : digest.digest()) hex.append(String.format(java.util.Locale.ROOT, "%02x", b & 255));
            return hex.toString();
        } catch (java.security.NoSuchAlgorithmException e) { throw new IOException(e); }
    }

    private int dp(int n) { return Math.round(n * getResources().getDisplayMetrics().density); }
    private TextView text(LinearLayout parent, String value, int size, int color) {
        TextView v = new TextView(this);
        v.setText(value); v.setTextSize(size); v.setTextColor(color);
        v.setPadding(0, dp(10), 0, dp(10)); parent.addView(v);
        return v;
    }
    private Button button(LinearLayout parent, String title, View.OnClickListener click) {
        Button b = new Button(this);
        b.setText(title); b.setAllCaps(false); b.setTextColor(0xff10242b);
        b.setBackgroundTintList(android.content.res.ColorStateList.valueOf(0xffe5eeee));
        b.setOnClickListener(click); parent.addView(b, -1, -2); return b;
    }
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        library = new File(getFilesDir(), "apps");
        ScrollView scroll = new ScrollView(this); scroll.setBackgroundColor(0xff10242b);
        LinearLayout body = new LinearLayout(this); body.setOrientation(LinearLayout.VERTICAL);
        body.setPadding(dp(24), dp(38), dp(24), dp(24)); scroll.addView(body);
        text(body, "安卓容器", 30, 0xffffffff);
        text(body, "Android 13  ·  本机运行", 16, 0xffa1dece);
        CheckBox hardware = new CheckBox(this);
        hardware.setText("硬件加速（试用）");
        hardware.setTextColor(0xffbfd0d4);
        hardware.setChecked(getSharedPreferences("display", MODE_PRIVATE).getBoolean("hwui", false));
        hardware.setOnCheckedChangeListener((button, checked) ->
                getSharedPreferences("display", MODE_PRIVATE).edit().putBoolean("hwui", checked).apply());
        body.addView(hardware);
        if (new File(getFilesDir(), "local-system.zip").isFile())
            button(body, "启动 Android 桌面", v -> startActivity(new Intent(this, MainActivity.class)
                    .putExtra("system", true)));
        picker = button(body, "导入 APK", v -> startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE).setType("application/vnd.android.package-archive"), PICK));
        picker.setBackgroundTintList(android.content.res.ColorStateList.valueOf(0xff82dec0));
        text(body, "只导入可信的单个 APK。应用与容器共享权限，数据保存在本机。", 14, 0xffbfd0d4);
        status = text(body, "", 14, 0xffffce88);
        text(body, "我的应用", 20, 0xffffffff);
        list = new LinearLayout(this); list.setOrientation(LinearLayout.VERTICAL); body.addView(list);
        setContentView(scroll);
    }
    @Override protected void onResume() { super.onResume(); refresh(); }
    private void refresh() {
        list.removeAllViews();
        if (bundled()) {
            if (!new File(library, SAMPLE + ".apk").isFile())
                button(list, "计算器 · 导入并打开示例", v -> enqueue(null)).setEnabled(!importing);
        } else if (new File(getFilesDir(), "target.apk").isFile()) {
            button(list, "运行已部署的 APK", v -> launch(null));
        }
        File[] apps = library.listFiles((dir, name) -> name.endsWith(".apk"));
        if (apps == null) return;
        Arrays.sort(apps);
        for (File f : apps) {
            String pkg = f.getName().substring(0, f.getName().length()-4);
            button(list, SAMPLE.equals(pkg) ? "计算器" : pkg, v -> launch(pkg));
        }
    }
    private boolean bundled() {
        try (InputStream ignored = getAssets().open("runner.apk")) { return true; }
        catch (IOException e) { return false; }
    }
    private void launch(String pkg) {
        Intent intent = new Intent(this, MainActivity.class).setAction(Intent.ACTION_MAIN)
                .putExtra("bundled", bundled()).putExtra("package", pkg);
        if (pkg != null && new File(getFilesDir(), "local-system.zip").isFile())
            intent.putExtra("system", true);
        startActivity(intent);
    }
    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK || result != RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        if (!"content".equals(uri.getScheme())) return;
        enqueue(uri);
    }
    private void enqueue(Uri uri) {
        if (importing) return;
        importing = true;
        picker.setEnabled(false); status.setText("正在导入…");
        imports.execute(() -> {
            String message, imported = null;
            try {
                imported = importApk(uri);
                message = "已导入 " + imported;
            } catch (Exception e) { message = "导入失败：" + e.getMessage(); }
            String label = message, pkg = imported;
            runOnUiThread(() -> {
                if (isDestroyed()) return;
                importing = false;
                picker.setEnabled(true); status.setText(label); refresh();
                if (uri == null && pkg != null && hasWindowFocus()) launch(pkg);
            });
        });
    }
    private String importApk(Uri uri) throws IOException {
        Files.createDirectories(library.toPath());
        File tmp = File.createTempFile("import-", ".apk", getCacheDir());
        try {
            try (InputStream in = uri == null ? getAssets().open("calculator.apk") : getContentResolver().openInputStream(uri);
                 FileOutputStream out = new FileOutputStream(tmp)) {
                if (in == null) throw new IOException("无法读取文件");
                byte[] buf = new byte[65536]; long size = 0;
                for (int n; (n = in.read(buf)) != -1;) {
                    if ((size += n) > 512L * 1024 * 1024) throw new IOException("APK 超过 512 MB");
                    out.write(buf, 0, n);
                }
                out.getFD().sync();
            }
            PackageInfo p = inspect(getPackageManager(), tmp);
            File dest = new File(library, p.packageName + ".apk");
            if (dest.exists() && !profile(p).equals(profile(inspect(getPackageManager(), dest))))
                throw new IOException("同名应用的签名不同，已保留原应用");
            if (!tmp.setReadOnly()) throw new IOException("无法保存 APK");
            Files.move(tmp.toPath(), dest.toPath(), StandardCopyOption.ATOMIC_MOVE);
            return p.packageName;
        } finally { tmp.delete(); }
    }
}
