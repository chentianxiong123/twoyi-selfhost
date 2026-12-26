package io.androidcontainer.sketch;

import android.graphics.*;
import android.os.ParcelFileDescriptor;
import android.system.Os;
import android.view.Surface;
import android.view.SurfaceControl;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;

// Separate guest classpath APK. All framework objects here belong to guest ART.
public final class Sketch {
    private static final int[] COLORS = {0xff165a55, 0xffe06446, 0xff536cd5, 0xffd69b26};
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Bitmap paper = Bitmap.createBitmap(480, 800, Bitmap.Config.ARGB_8888);
    private final Canvas ink = new Canvas(paper);
    private boolean drawing;
    private int lastX, lastY, selected;

    private Sketch() {
        paper.eraseColor(0xfff8f6ef);
        paint.setStrokeCap(Paint.Cap.ROUND);
        paint.setColor(0xffd8d7d1);
        for (int y = 116; y < 800; y += 24)
            for (int x = 24; x < 480; x += 24) ink.drawCircle(x, y, 1.5f, paint);
    }

    private void event(int action, int x, int y) {
        if (action == 1) {
            drawing = y >= 96;
            if (!drawing) {
                if (x >= 384) paper.eraseColor(0xfff8f6ef);
                else selected = x / 96;
            }
            lastX = x; lastY = y;
        }
        if (drawing && action != 4) {
            paint.setColor(COLORS[selected]);
            paint.setStrokeWidth(12);
            ink.drawLine(lastX, lastY, x, y, paint);
            ink.drawCircle(x, y, 6, paint);
            lastX = x; lastY = y;
        }
        if (action == 2 || action == 4) drawing = false;
    }

    private void draw(Canvas c, int frame) {
        c.drawBitmap(paper, 0, 0, null);
        paint.setColor(0xff19282e);
        c.drawRect(0, 0, 480, 96, paint);
        for (int i = 0; i < COLORS.length; ++i) {
            int x = 48 + i * 96;
            if (selected == i) {
                paint.setColor(Color.WHITE);
                c.drawCircle(x, 48, 31, paint);
            }
            paint.setColor(COLORS[i]);
            c.drawCircle(x, 48, 24, paint);
        }
        paint.setColor(Color.WHITE);
        paint.setStrokeWidth(6);
        c.drawLine(417, 33, 447, 63, paint);
        c.drawLine(417, 63, 447, 33, paint);
        paint.setColor(0xff78cfbc);
        if (frame >= 0) c.drawRect(0, 92, (frame + 1) * 2, 96, paint);
    }

    public static void main(String[] args) throws Exception {
        System.err.println("Sketch: vm=" + System.getProperty("java.vm.version") + " classpath=" + System.getProperty("java.class.path"));
        int frames = Integer.parseInt(args[0]);
        ParcelFileDescriptor step = ParcelFileDescriptor.adoptFd(Integer.parseInt(System.getenv("AC_STEP_FD")));
        SurfaceControl layer = new SurfaceControl.Builder().setName("Guest Sketch").setBufferSize(480, 800)
                .setFormat(PixelFormat.RGBA_8888).build();
        Surface surface = new Surface(layer);
        try (SurfaceControl.Transaction tx = new SurfaceControl.Transaction()) {
            tx.setLayer(layer, 5).setVisibility(layer, true).apply();
        }
        Sketch app = new Sketch();
        ByteBuffer packet = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN);
        for (int frame = 0; frames == 0 || frame < frames; ++frame) {
            if (frame > 0) {
                packet.clear();
                if (Os.read(step.getFileDescriptor(), packet) != 16 || packet.getInt(0) != frame)
                    throw new IllegalStateException("WindowStep sequence");
                int action = packet.getInt(4), x = packet.getInt(8), y = packet.getInt(12);
                if (action != 0) {
                    app.event(action, x, y);
                    if (frames > 0) System.err.println("Window: touch frame=" + frame + " action=" + action + " x=" + x + " y=" + y);
                }
            }
            Canvas c = surface.lockCanvas(null);
            try { app.draw(c, frames == 0 ? -1 : frame); } finally { surface.unlockCanvasAndPost(c); }
            if (frame == 0 || frame + 1 == frames) System.err.println("Sketch: Canvas posted=" + (frame + 1));
        }
        // Keep the producer alive until the host has latched the last buffer.
        Os.read(step.getFileDescriptor(), new byte[1], 0, 1);
        surface.release();
        layer.release();
        step.close();
    }
}
