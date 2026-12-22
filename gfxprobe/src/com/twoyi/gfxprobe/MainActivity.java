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
import java.nio.charset.StandardCharsets;

public class MainActivity extends Activity {
    static { System.loadLibrary("gfxprobe"); }
    private native String runProbe(Surface surface);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        final SurfaceView surfaceView = new SurfaceView(this);
        // Keep diagnostic colors in a small, centered target. The probe writes
        // three known frames, so a full-screen SurfaceView is needlessly jarring.
        FrameLayout frame = new FrameLayout(this);
        frame.setBackgroundColor(0xff101820);
        FrameLayout.LayoutParams surfaceParams = new FrameLayout.LayoutParams(
                (int) (128 * getResources().getDisplayMetrics().density),
                (int) (128 * getResources().getDisplayMetrics().density), Gravity.CENTER);
        frame.addView(surfaceView, surfaceParams);
        surfaceView.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override public void surfaceCreated(SurfaceHolder holder) {
                android.util.Log.i("GFXPROBE", "surfaceCreated");
                final Surface surface = holder.getSurface();
                new Thread(() -> {
                    final String report = runProbe(surface);
                    android.util.Log.i("GFXPROBE", "native probe returned bytes=" + report.length());
                    try (FileOutputStream out = new FileOutputStream(
                            new File(getFilesDir(), "gfx_report.txt"))) {
                        out.write(report.getBytes(StandardCharsets.UTF_8));
                    } catch (Exception e) {
                        android.util.Log.e("GFXPROBE", "write failed", e);
                    }
                }, "gfxprobe").start();
            }
            @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {}
            @Override public void surfaceDestroyed(SurfaceHolder holder) {
                android.util.Log.i("GFXPROBE", "surfaceDestroyed");
            }
        });
        setContentView(frame);
    }
}
