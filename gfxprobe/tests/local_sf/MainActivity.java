package io.androidcontainer.localsf;

import android.app.Activity;
import android.os.Bundle;
import android.util.Log;
import android.view.*;
import android.widget.FrameLayout;
import java.io.*;
import java.util.zip.*;

public final class MainActivity extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("localsf"); }
    private native boolean run(Surface window, String root);
    private static final java.util.concurrent.atomic.AtomicBoolean running =
            new java.util.concurrent.atomic.AtomicBoolean();
    private boolean started;
    @Override public void onCreate(Bundle b) {
        super.onCreate(b);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        SurfaceView view = new SurfaceView(this);
        FrameLayout frame = new FrameLayout(this);
        int w = (int)(128 * getResources().getDisplayMetrics().density);
        frame.addView(view, new FrameLayout.LayoutParams(w, w*800/480, Gravity.CENTER));
        view.getHolder().addCallback(this);
        setContentView(frame);
    }
    private File prepare() throws IOException {
        File root = new File(getFilesDir(), "r");
        if (root.exists()) {
            try (java.util.stream.Stream<java.nio.file.Path> paths = java.nio.file.Files.walk(root.toPath())) {
                for (java.nio.file.Path path : paths.sorted(java.util.Comparator.reverseOrder()).toArray(java.nio.file.Path[]::new))
                    java.nio.file.Files.delete(path);
            }
        }
        for (String dir : new String[]{"dev/socket", "dev/vbinder", "dev/hwbinder", "tmp", "data/anr"})
            if (!new File(root, dir).mkdirs()) throw new IOException(dir);
        // The debug runner stages this archive once via run-as. No arbitrary
        // root or executable name is accepted from an activity intent.
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(
                openFileInput("local-sf.zip")))) {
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
        return root;
    }
    @Override public void surfaceCreated(SurfaceHolder holder) {
        if (started || !running.compareAndSet(false, true)) return;
        started = true;
        Surface surface = holder.getSurface();
        new Thread(() -> {
            try {
                File root = prepare();
                Log.i("ACLocal", "root=" + root + " uid=" + android.os.Process.myUid());
                Log.i("ACLocal", run(surface, root.getPath()) ? "PASS local SF" : "FAIL local SF");
            } catch (Exception e) { Log.e("ACLocal", "FAIL prepare", e); }
            finally {
                running.set(false);
                runOnUiThread(() -> getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
            }
        }, "LocalSF").start();
    }
    @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int height) {}
    @Override public void surfaceDestroyed(SurfaceHolder h) {}
}
