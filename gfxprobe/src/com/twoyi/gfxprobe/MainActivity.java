package com.twoyi.gfxprobe;

import android.app.Activity;
import android.os.Bundle;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.Gravity;
import android.widget.FrameLayout;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;

public class MainActivity extends Activity {
    static { System.loadLibrary("gfxprobe"); }
    private volatile int surfaceGeneration;
    private native String runGuestFrame(Surface surface, String guestRoot, int generation);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        final File guestRoot;
        try {
            boolean dynamic = java.util.Arrays.asList(getAssets().list("guest13/system/bin"))
                    .contains("linker64");
            guestRoot = new File(getFilesDir(), dynamic ? "guest-root" : "ndk-root");
            android.util.Log.i("GUESTFRAME", "RUNTIME " + (dynamic ? "guest13" : "ndk-static"));
            File guestBin = new File(guestRoot, "system/bin");
            copyAsset("guest13/system/bin/frame_guest", new File(guestBin, "frame_guest"));
            if (dynamic) {
                for (String name : new String[]{"system/bin/linker64", "system/lib64/ld-android.so",
                        "system/lib64/libdl.so", "system/lib64/libc.so", "linkerconfig/ld.config.txt",
                        "system/lib64/hw/gralloc.container.so", "system/lib64/hw/hwcomposer.container.so"})
                    copyAsset("guest13/" + name, new File(guestRoot, name));
            }
            File guestExe = new File(guestBin, "frame_guest");
            if (!guestExe.setExecutable(true, true))
                throw new IllegalStateException("cannot mark guest fixture executable");
        } catch (Exception e) {
            throw new IllegalStateException("cannot prepare app-private guest fixture", e);
        }
        final SurfaceView surfaceView = new SurfaceView(this);
        FrameLayout frame = new FrameLayout(this);
        frame.setBackgroundColor(0xff101820);
        FrameLayout.LayoutParams surfaceParams = new FrameLayout.LayoutParams(
                (int) (128 * getResources().getDisplayMetrics().density),
                (int) (128 * getResources().getDisplayMetrics().density * 800 / 480), Gravity.CENTER);
        frame.addView(surfaceView, surfaceParams);
        surfaceView.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override public void surfaceCreated(SurfaceHolder holder) {
                android.util.Log.i("GUESTFRAME", "surfaceCreated");
                final Surface surface = holder.getSurface();
                final int generation = ++surfaceGeneration;
                // Post a parent buffer so SurfaceView can finish its first draw.
                android.graphics.Canvas canvas = holder.lockCanvas();
                if (canvas != null) {
                    canvas.drawColor(0xff101820);
                    holder.unlockCanvasAndPost(canvas);
                }
                new Thread(() -> {
                    final String report = runGuestFrame(surface, guestRoot.getAbsolutePath(), generation);
                    if (generation != surfaceGeneration) return;
                    android.util.Log.i("GUESTFRAME", "native path returned bytes=" + report.length());
                    try (FileOutputStream out = new FileOutputStream(
                            new File(getFilesDir(), "guest_frame_report.txt"))) {
                        out.write(report.getBytes(StandardCharsets.UTF_8));
                    } catch (Exception e) {
                        android.util.Log.e("GUESTFRAME", "report write failed", e);
                    }
                }, "gfxprobe").start();
            }
            @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {}
            @Override public void surfaceDestroyed(SurfaceHolder holder) {
                ++surfaceGeneration;
                android.util.Log.i("GUESTFRAME", "surfaceDestroyed");
            }
        });
        setContentView(frame);
    }

    private void copyAsset(String asset, File target) throws Exception {
        File dir = target.getParentFile();
        if (!dir.mkdirs() && !dir.isDirectory()) throw new IllegalStateException("cannot create " + dir);
        try (InputStream in = getAssets().open(asset);
             FileOutputStream out = new FileOutputStream(target)) {
            byte[] buf = new byte[8192];
            int n;
            while ((n = in.read(buf)) >= 0) out.write(buf, 0, n);
        }
    }
}
