package com.twoyi.gfxprobe;

import android.app.Activity;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.util.Log;
import android.view.Gravity;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.WindowManager;
import android.widget.FrameLayout;

// One outbound connection to an adb reverse socket. No network permission.
public final class MainActivity extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("render"); }
    private native boolean renderScene(Surface surface, int fd);
    private boolean started;

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        SurfaceView view = new SurfaceView(this);
        FrameLayout frame = new FrameLayout(this);
        frame.setBackgroundColor(0xff101820);
        int width = (int)(128 * getResources().getDisplayMetrics().density);
        frame.addView(view, new FrameLayout.LayoutParams(width, width * 800 / 480, Gravity.CENTER));
        view.getHolder().addCallback(this);
        setContentView(frame);
    }
    @Override public void surfaceCreated(SurfaceHolder holder) {
        if (started) return;
        started = true;
        String name = getIntent().getStringExtra("channel");
        if (name == null || !name.matches("ac-render-[0-9a-f]{16}")) { finish(); return; }
        Surface surface = holder.getSurface();
        new Thread(() -> {
            try (LocalSocket socket = new LocalSocket()) {
                socket.connect(new LocalSocketAddress(name, LocalSocketAddress.Namespace.ABSTRACT));
                int uid = socket.getPeerCredentials().getUid();
                if (uid != 2000 && uid != 0) throw new SecurityException("not adb");
                try (ParcelFileDescriptor fd = ParcelFileDescriptor.dup(socket.getFileDescriptor())) {
                    if (!renderScene(surface, fd.getFd())) Log.e("ACRender", "No preview posted");
                }
            } catch (Exception e) { Log.e("ACRender", "Connection failed", e); }
        }, "ACRender").start();
    }
    @Override public void surfaceChanged(SurfaceHolder h, int format, int width, int height) {}
    @Override public void surfaceDestroyed(SurfaceHolder holder) {}
}
