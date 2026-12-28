package io.androidcontainer.localsf;

import android.app.Activity;
import android.os.Bundle;
import android.os.SystemClock;
import java.util.ArrayDeque;
import android.util.Log;
import android.view.*;
import android.widget.FrameLayout;
import java.io.*;
import java.util.zip.*;
import java.nio.file.*;
import java.nio.file.attribute.BasicFileAttributes;

public final class MainActivity extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("localsf"); }
    private static native boolean rememberMainStack();
    private native boolean run(Surface window, String root, boolean sketch, boolean live, boolean activity);
    private static final java.util.concurrent.atomic.AtomicBoolean running =
            new java.util.concurrent.atomic.AtomicBoolean();
    private boolean started, live, sketch, activity, bundled;
    private volatile boolean closed;
    private final ArrayDeque<int[]> touches = new ArrayDeque<>();
    private SurfaceView view;
    private android.widget.TextView loading;
    private boolean firstFrame;
    private boolean verifyTouch;
    private int pointer = -1;

    @Override public synchronized void onBackPressed() {
        if (!activity || closed || !started) {
            super.onBackPressed();
            return;
        }
        touches.addLast(new int[]{4, 0, 0});
        notifyAll();
    }

    private synchronized boolean touch(View v, MotionEvent e) {
        int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) pointer = e.getPointerId(0);
        if (pointer < 0 || action == MotionEvent.ACTION_POINTER_DOWN) return true;
        if (action == MotionEvent.ACTION_POINTER_UP) {
            if (e.getPointerId(e.getActionIndex()) != pointer) return true;
            action = MotionEvent.ACTION_UP;
        }
        int i = e.findPointerIndex(pointer);
        if (i < 0 || action > MotionEvent.ACTION_CANCEL) return true;
        int x = Math.max(0, Math.min(479, (int)(e.getX(i) * 480 / v.getWidth())));
        int y = Math.max(0, Math.min(799, (int)(e.getY(i) * 800 / v.getHeight())));
        // Keep transitions, but collapse high-frequency move samples between frames.
        if (action == MotionEvent.ACTION_MOVE && !touches.isEmpty() &&
                touches.getLast()[0] == MotionEvent.ACTION_MOVE) touches.removeLast();
        if (touches.size() >= 32) {
            touches.clear();
            action = MotionEvent.ACTION_CANCEL;
        }
        touches.addLast(new int[]{action, x, y});
        notifyAll();
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) pointer = -1;
        return true;
    }

    // The render thread polls independently for Activity, once per present for
    // deterministic scenes. Never block the UI
    // waiting for the guest. The optional fixture only dispatches to our view.
    private synchronized int[] pollTouch() {
        // The native Activity loop only polls after its first successful present.
        if (activity && !firstFrame) {
            firstFrame = true;
            view.post(() -> loading.setVisibility(View.GONE));
        }
        if (verifyTouch) {
            verifyTouch = false;
            view.post(() -> {
                long start = SystemClock.uptimeMillis();
                for (int[] p : new int[][]{{0,1,1}, {2,3,2}, {1,2,3}, {0,0,0}, {3,0,0}}) {
                    MotionEvent e = MotionEvent.obtain(start, SystemClock.uptimeMillis(), p[0],
                            view.getWidth() * p[1] / 4f, view.getHeight() * p[2] / 4f, 0);
                    try { view.dispatchTouchEvent(e); } finally { e.recycle(); }
                }
            });
        }
        if (live && !activity && !closed && touches.isEmpty()) {
            try { wait(200); } catch (InterruptedException ex) {
                Thread.currentThread().interrupt();
                closed = true;
            }
        }
        return closed && live ? new int[0] : touches.pollFirst();
    }

    @Override public void onCreate(Bundle b) {
        super.onCreate(b);
        if (android.content.Intent.ACTION_MAIN.equals(getIntent().getAction())) {
            bundled = getIntent().getBooleanExtra("bundled", false);
            if (bundled) activity = live = true;
            else try (ZipFile archive = new ZipFile(new File(getFilesDir(), "local-sf.zip"))) {
                live = archive.getEntry("data/sketch.apk") != null;
                activity = archive.getEntry("system/framework/framework-res.apk") != null;
            } catch (IOException e) {
                android.widget.Toast.makeText(this, "请先准备客体运行文件", android.widget.Toast.LENGTH_LONG).show();
                finish();
                return;
            }
        } else live = getIntent().getBooleanExtra("live", false);
        if (getIntent().getBooleanExtra("activity", false)) activity = live = true;
        sketch = live || getIntent().getBooleanExtra("sketch", false);
        if (!live || getIntent().getBooleanExtra("verify",false)) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        verifyTouch = getIntent().getBooleanExtra("verifyTouch", false);
        view = new SurfaceView(this) {
            @Override protected void onMeasure(int width, int height) {
                int w = Math.min(MeasureSpec.getSize(width), MeasureSpec.getSize(height) * 3 / 5);
                setMeasuredDimension(w, w * 5 / 3);
            }
        };
        view.setOnTouchListener(this::touch);
        FrameLayout frame = new FrameLayout(this);
        frame.addView(view, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        if (activity) {
            loading = new android.widget.TextView(this);
            loading.setGravity(Gravity.CENTER);
            loading.setTextSize(18);
            loading.setTextColor(0xffa1dece);
            loading.setBackgroundColor(0xff10242b);
            loading.setClickable(true);
            frame.addView(loading, -1, -1);
        }
        view.getHolder().addCallback(this);
        setContentView(frame);
    }
    private File prepare() throws IOException {
        File root = new File(getFilesDir(), "r");
        // Preserve app files in place, even if the process dies mid-extraction.
        // Do not follow links or walk the retained application trees.
        Path homes = new File(root, "data/user").toPath();
        if (root.exists()) Files.walkFileTree(root.toPath(), new SimpleFileVisitor<Path>() {
            @Override public FileVisitResult preVisitDirectory(Path dir, BasicFileAttributes attrs) {
                return dir.equals(homes) ? FileVisitResult.SKIP_SUBTREE : FileVisitResult.CONTINUE;
            }
            @Override public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException {
                Files.delete(file); return FileVisitResult.CONTINUE;
            }
            @Override public FileVisitResult postVisitDirectory(Path dir, IOException error) throws IOException {
                if (error != null) throw error;
                if (!homes.startsWith(dir)) Files.delete(dir);
                return FileVisitResult.CONTINUE;
            }
        });
        for (String dir : new String[]{"dev/socket", "dev/vbinder", "dev/hwbinder", "tmp", "data/anr", "data/dalvik-cache/arm64", "data/misc/apexdata/com.android.art/dalvik-cache/arm64"})
            if (!new File(root, dir).mkdirs()) throw new IOException(dir);
        // The debug runner stages this archive once via run-as. No arbitrary
        // root or executable name is accepted from an activity intent.
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(
                bundled ? getAssets().open("local-sf.zip") : openFileInput("local-sf.zip")))) {
            byte[] block = new byte[65536];
            ZipEntry item;
            while ((item = zip.getNextEntry()) != null) {
                File file = new File(root, item.getName());
                if (!file.getCanonicalPath().startsWith(root.getCanonicalPath()+"/")) throw new IOException("bad name");
                File dir = file.getParentFile();
                if (!dir.mkdirs() && !dir.isDirectory()) throw new IOException(dir.toString());
                try (OutputStream out = new FileOutputStream(file)) {
                    int n;
                    while ((n = zip.read(block)) > 0) out.write(block, 0, n);
                }
                if (!file.setReadOnly()) throw new IOException("chmod " + file);
            }
        }
        if (activity) {
            for (String file : new String[]{"runner.apk", "target.apk"}) {
                File dest = new File(root, "data/" + file);
                String pkg = getIntent().getStringExtra("package");
                if (file.equals("target.apk") && pkg != null) {
                    if (!pkg.matches("[a-zA-Z0-9_.]+")) throw new IOException("bad package");
                    Files.copy(new File(getFilesDir(), "apps/" + pkg + ".apk").toPath(), dest.toPath());
                } else if (bundled) {
                    try (InputStream in = getAssets().open(file.equals("target.apk") ? "calculator.apk" : file)) {
                        Files.copy(in, dest.toPath());
                    }
                } else Files.copy(new File(getFilesDir(), file).toPath(), dest.toPath());
                if (!dest.setReadOnly()) throw new IOException(file);
            }
            android.content.pm.PackageInfo target = HomeActivity.inspect(getPackageManager(), new File(root, "data/target.apk"));
            String profile = HomeActivity.profile(target);
            Files.createDirectories(homes.resolve("0").resolve(profile).resolve(target.packageName));
            Files.write(new File(root, "data/profile").toPath(), profile.getBytes(java.nio.charset.StandardCharsets.US_ASCII));
        }
        return root;
    }
    @Override public void surfaceCreated(SurfaceHolder holder) {
        if (started || isFinishing() || isDestroyed() || !holder.getSurface().isValid()) return;
        if (!running.compareAndSet(false, true)) {
            view.postDelayed(() -> surfaceCreated(holder), 150);
            return;
        }
        if (!rememberMainStack()) {
            running.set(false);
            Log.e("ACLocal", "FAIL prepare main stack");
            return;
        }
        started = true;
        closed = false;
        firstFrame = false;
        if (activity) {
            loading.setText("正在启动应用…");
            loading.setVisibility(View.VISIBLE);
        }
        Surface surface = holder.getSurface();
        int[] location = new int[2];
        view.getLocationOnScreen(location);
        String viewport = "viewport=" + location[0] + "," + location[1] + "," + view.getWidth() + "," + view.getHeight();
        new Thread(() -> {
            try {
                File root = prepare();
                if (closed) return;
                if (activity) try (PrintWriter out = new PrintWriter(new File(root, "data/viewport.log"))) {
                    out.println(viewport);
                }
                Log.i("ACLocal", "root=" + root + " uid=" + android.os.Process.myUid());
                boolean ok = run(surface, root.getPath(), sketch, live, activity);
                Log.i("ACLocal", ok ? "PASS local SF" : "FAIL local SF");
                if (!ok) showFailure();
                else if (activity && !closed) runOnUiThread(this::finish);
            } catch (Exception e) {
                Log.e("ACLocal", "FAIL prepare", e);
                showFailure();
            }
            finally {
                running.set(false);
                runOnUiThread(() -> {
                    getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                    started = false;
                    if (closed && live) surfaceCreated(view.getHolder());
                });
            }
        }, "LocalSF").start();
    }
    private void showFailure() {
        if (activity) runOnUiThread(() -> {
            if (closed || isFinishing() || isDestroyed()) return;
            loading.setText(firstFrame ? "应用运行中断\n请返回后重新打开" : "应用启动失败\n请返回并检查所选 APK");
            loading.setVisibility(View.VISIBLE);
        });
    }
    @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int height) {}
    @Override public synchronized void surfaceDestroyed(SurfaceHolder h) {
        closed = true;
        touches.clear();
        pointer = -1;
        notifyAll();
    }
}
