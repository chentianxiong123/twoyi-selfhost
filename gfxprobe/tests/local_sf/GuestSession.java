package io.androidcontainer.localsf;

import android.content.ContextWrapper;
import android.content.Intent;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.*;
import java.io.*;
import java.nio.file.*;
import java.util.ArrayDeque;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.zip.*;
import io.androidcontainer.input.ImeProtocol;

/** The worker owns the guest and GPU resources. Only its current UI may replace the display. */
final class GuestSession extends ContextWrapper {
    static { System.loadLibrary("localsf"); }
    private static native boolean rememberMainStack();
    private static native long acquireWindow(Surface surface);
    private native boolean run(String root, boolean sketch, boolean live, boolean activity, boolean system, int seconds);
    private static final AtomicBoolean running = new AtomicBoolean();
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final ArrayDeque<int[]> touches = new ArrayDeque<>();
    private final boolean live, sketch, activity, bundled, system, appHwui, isolated, desktop, nativeDns, nativeBinder;
    private final String targetPackage, targetUrl;
    private MainActivity owner;
    private SurfaceView display;
    private long generation;
    private boolean started, finished, success, firstFrame, verifyTouch, windowChanged, gestureActive;
    private volatile boolean closed;
    private int pointer = -1;
    private int imeSerial;
    private int[] imeState;
    private String viewport;

    GuestSession(MainActivity host, boolean live, boolean activity, boolean bundled) {
        super(host.getApplicationContext());
        Intent intent = host.getIntent();
        this.live = live;
        system = intent.getBooleanExtra("system", false);
        desktop = system && intent.getBooleanExtra("desktop", true);
        nativeDns = system && intent.getBooleanExtra("nativeDns", true);
        nativeBinder = system && intent.getBooleanExtra("nativeBinder", true);
        appHwui = desktop || system && intent.getBooleanExtra("hwui",
                getSharedPreferences("display", MODE_PRIVATE).getBoolean("hwui", false));
        isolated = system && intent.getBooleanExtra("verify", false);
        this.activity = activity && !system;
        this.bundled = bundled && !system;
        sketch = live || intent.getBooleanExtra("sketch", false);
        verifyTouch = intent.getBooleanExtra("verifyTouch", false);
        targetPackage = intent.getStringExtra("package");
        targetUrl = intent.getStringExtra("url");
    }

    // Headless development entry point. Never accept a program or root from an Intent.
    GuestSession(android.content.Context context) {
        super(context.getApplicationContext());
        live = sketch = true;
        activity = bundled = false;
        system = true;
        // SystemUI still creates EGL contexts when the display is offscreen.
        appHwui = true;
        desktop = false;
        nativeDns = true;
        nativeBinder = true;
        isolated = true;
        targetPackage = null;
        targetUrl = null;
        if (!rememberMainStack()) throw new IllegalStateException("main stack unavailable");
    }

    boolean runSystem(int seconds) throws IOException {
        if (seconds < 30 || seconds > 180) throw new IllegalArgumentException("observation must be 30..180 seconds");
        if (!running.compareAndSet(false, true)) throw new IllegalStateException("session active");
        try {
            File root = prepare(true);
            try (HostNetwork network = new HostNetwork(this, root.toPath())) {
                return run(root.getPath(), true, true, false, true, seconds);
            }
        } finally { running.set(false); }
    }

    synchronized void bind(MainActivity host) {
        owner = host;
        if (finished) host.ended(success, firstFrame);
        else if (firstFrame) host.ready();
    }

    synchronized void unbind(MainActivity host, boolean changing) {
        if (host != owner) return;
        detach(host, generation);
        owner = null;
        if (!changing) closed = true;
        notifyAll();
    }

    synchronized long attach(MainActivity host, SurfaceView view) {
        if (host != owner || closed || finished) return 0;
        display = view;
        windowChanged = true;
        ++generation;
        int[] xy = new int[2];
        view.getLocationOnScreen(xy);
        viewport = "viewport=" + xy[0] + "," + xy[1] + "," + view.getWidth() + "," + view.getHeight();
        start();
        if (view instanceof GuestInputView && imeState != null) {
            int[] state = imeState; ui.post(() -> { if (view == display) ((GuestInputView)view).receive(state); });
        }
        return generation;
    }

    synchronized void detach(MainActivity host, long expected) {
        if (host != owner || generation != expected || display == null) return;
        display = null;
        windowChanged = true;
        touches.removeIf(p -> p.length == 3);
        // A DOWN already delivered to the guest must not survive losing input focus.
        if (gestureActive) touches.addLast(new int[]{MotionEvent.ACTION_CANCEL, 0, 0});
        pointer = -1;
        if (!activity && !system) closed = true;
        notifyAll();
    }

    synchronized int imeCommand(MainActivity host, int epoch, int op, int a, int b, int c, CharSequence text) {
        if (host != owner || !system || closed || finished || display == null || imeState == null ||
                imeState[2] != epoch || (imeState[10] & ImeProtocol.ACTIVE) == 0 || touches.size() >= 128) return 0;
        int[] p = ImeProtocol.packet(op, epoch, ++imeSerial, a, b, text); p[6] = c;
        touches.addLast(p); notifyAll(); return imeSerial;
    }
    synchronized void suspendIme(MainActivity host) {
        if (host != owner) return;
        if (imeState != null && (imeState[10] & ImeProtocol.ACTIVE) != 0 && !closed && !finished) {
            touches.addLast(ImeProtocol.packet(ImeProtocol.FINISH, imeState[2], ++imeSerial, 0, 0, null));
            touches.addLast(ImeProtocol.packet(ImeProtocol.HIDE, imeState[2], ++imeSerial, 0, 0, null));
        }
        if (display instanceof GuestInputView) ((GuestInputView)display).releaseInput();
    }
    // Render-thread callback. Text is not written to any session journal or log.
    private synchronized void imeState(int[] state) {
        if (!ImeProtocol.valid(state, true) || closed || finished) return;
        if (imeState != null && (state[2] < imeState[2] ||
                (state[2] == imeState[2] && state[3] < imeState[3]))) return;
        imeState = state;
        SurfaceView target = display;
        ui.post(() -> { if (target != null && target == display && !closed && !finished)
            ((GuestInputView)target).receive(state); });
    }

    // Called only on the render thread. Coalesce rapid replacements before consuming
    // them. Pin the native window under the same lock as detach, never during GPU waits.
    private synchronized long pollWindow() {
        if (!windowChanged) return -1;
        windowChanged = false;
        if (display == null) return 0;
        Surface surface = display.getHolder().getSurface();
        return surface.isValid() ? acquireWindow(surface) : 0;
    }

    synchronized boolean back(MainActivity host) {
        if (host != owner || !(activity || system) || closed || !started || finished) return false;
        touches.addLast(new int[]{4, 0, 0});
        notifyAll();
        return true;
    }

    synchronized boolean touch(View v, MotionEvent e) {
        if (v != display || closed || finished) return true;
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
        if (touches.size() >= 128) {
            touches.removeIf(p -> p.length == 3);
            action = MotionEvent.ACTION_CANCEL;
        }
        touches.addLast(new int[]{action, x, y});
        notifyAll();
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) pointer = -1;
        return true;
    }

    private synchronized int[] pollTouch() {
        if (activity && !firstFrame) {
            firstFrame = true;
            ui.post(() -> { if (owner != null && !finished) owner.ready(); });
        }
        if (verifyTouch && display != null) {
            verifyTouch = false;
            SurfaceView view = display;
            ui.post(() -> {
                if (view != display) return;
                long start = SystemClock.uptimeMillis();
                for (int[] p : new int[][]{{0,1,1}, {2,3,2}, {1,2,3}, {0,0,0}, {3,0,0}}) {
                    MotionEvent e = MotionEvent.obtain(start, SystemClock.uptimeMillis(), p[0],
                            view.getWidth() * p[1] / 4f, view.getHeight() * p[2] / 4f, 0);
                    try { view.dispatchTouchEvent(e); } finally { e.recycle(); }
                }
            });
        }
        if (live && !activity && !system && !closed && touches.isEmpty()) {
            try { wait(200); } catch (InterruptedException ex) {
                Thread.currentThread().interrupt();
                closed = true;
            }
        }
        if (closed && live) return new int[0];
        int[] event = touches.pollFirst();
        if (event != null && event.length == 3 && event[0] != 4)
            gestureActive = event[0] == MotionEvent.ACTION_DOWN || event[0] == MotionEvent.ACTION_MOVE;
        return event;
    }

    // Native code requires both a completed host present and guest input readiness.
    private synchronized void framePresented() {
        if (firstFrame) return;
        firstFrame = true;
        ui.post(() -> { if (owner != null && !finished) owner.ready(); });
    }

    private synchronized void start() {
        if (started || closed || display == null) return;
        if (!running.compareAndSet(false, true)) {
            ui.postDelayed(this::start, 150);
            return;
        }
        if (!rememberMainStack()) {
            running.set(false);
            ended(false);
            return;
        }
        started = true;
        new Thread(() -> {
            boolean ok = false;
            try {
                File root = prepare(system);
                if (closed) return;
                if (activity || system) try (PrintWriter out = new PrintWriter(new File(root, "data/viewport.log"))) {
                    synchronized (this) { out.println(viewport); }
                }
                Log.i("ACLocal", "root=" + root + " uid=" + android.os.Process.myUid());
                try (HostNetwork network = system ? new HostNetwork(this, root.toPath()) : null) {
                    ok = run(root.getPath(), sketch, live, activity, system, 0);
                }
                Log.i("ACLocal", ok ? "PASS local SF" : "FAIL local SF");
            } catch (Exception e) {
                Log.e("ACLocal", "FAIL prepare", e);
            } finally {
                running.set(false);
                boolean result = ok;
                ui.post(() -> ended(result));
            }
        }, "LocalSF").start();
    }

    private synchronized void ended(boolean ok) {
        finished = true;
        imeState = null; touches.clear();
        if (display instanceof GuestInputView) ((GuestInputView)display).releaseInput();
        success = ok;
        if (owner != null && !closed) owner.ended(ok, firstFrame);
    }

    // Only explicit compatibility sessions use the bundled demo. The old
    // DNS client is inside libc; keep its linker and runtime from one build.
    private void restoreDemoRuntime(File root) throws IOException {
        java.util.Set<String> pending = new java.util.HashSet<>();
        if (!nativeBinder) pending.addAll(java.util.Arrays.asList(
                "system/lib64/libhidlbase.so", "apex/com.android.vndk.v33/lib64/libhidlbase.so",
                "system/lib64/libbinder.so", "apex/com.android.vndk.v33/lib64/libbinder.so"));
        if (!nativeDns) {
            pending.add("system/bin/linker64");
            pending.add("system/lib64/libnetd_client.so");
            for (String dir : new String[]{"system/lib64/", "apex/com.android.runtime/lib64/bionic/"})
                for (String lib : new String[]{"libc.so", "libdl.so", "libdl_android.so", "libm.so"})
                    pending.add(dir + lib);
        }
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(getAssets().open("local-sf.zip")))) {
            ZipEntry entry;
            while (!pending.isEmpty() && (entry = zip.getNextEntry()) != null) {
                if (!pending.remove(entry.getName())) continue;
                File file = new File(root, entry.getName());
                Files.copy(zip, file.toPath(), StandardCopyOption.REPLACE_EXISTING);
                if (!file.setReadOnly()) throw new IOException("chmod " + file);
            }
        }
        if (!pending.isEmpty()) throw new IOException("Missing demo runtime: " + pending);
    }

    private File prepare(boolean system) throws IOException {
        long preparing = SystemClock.elapsedRealtime();
        String runtimeStats = "";
        File root = new File(getFilesDir(), system ? (isolated ? "b-test" : "b") : "r");
        Path homes = new File(root, "data/user").toPath();
        GuestFiles.refresh(root.toPath(), system, isolated);
        for (String dir : new String[]{"dev/socket", "dev/vbinder", "dev/hwbinder", "tmp", "data/anr", "data/dalvik-cache/arm64", "data/misc/apexdata/com.android.art/dalvik-cache/arm64"})
            Files.createDirectories(new File(root, dir).toPath());
        if (system) for (String dir : new String[]{"system/users/0", "system/heapdump", "system_ce/0", "system_de/0",
                "misc/appcompat", "misc/user/0", "misc/profiles/cur/0", "misc/profiles/ref",
                "misc/shared_relro", "misc_ce/0", "misc_de/0",
                "user/0", "user_de/0", "app", "local/tmp", "vendor", "property"})
            Files.createDirectories(new File(root, "data/" + dir).toPath());
        // The debug runner stages this archive once via run-as. No arbitrary
        // root or executable name is accepted from an activity intent.
        if (system) {
            GuestFiles.Result result = GuestFiles.stage(root.toPath(), getFileStreamPath("local-system.zip").toPath());
            runtimeStats = result + " stageMs=" + (SystemClock.elapsedRealtime() - preparing);
            Log.i("ACLocal", runtimeStats);
        } else try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(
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
        if (system) {
            if (!nativeBinder || !nativeDns) restoreDemoRuntime(root);
            // Renderer choice is also available from the normal home screen.
            if (appHwui) Files.write(new File(root, "data/app-hwui").toPath(), new byte[]{1});
            if (desktop) Files.write(new File(root, "data/desktop-mode").toPath(), new byte[]{1});
            if (nativeDns) Files.write(new File(root, "data/native-dns").toPath(), new byte[]{1});
            if (nativeBinder) Files.write(new File(root, "data/native-binder").toPath(), new byte[]{1});
            File[] apps = new File(getFilesDir(), "apps").listFiles((dir, name) -> name.endsWith(".apk"));
            java.util.Set<Path> imports = new java.util.HashSet<>();
            java.util.Map<File, String> packages = new java.util.LinkedHashMap<>();
            if (apps != null) for (File apk : apps) {
                android.content.pm.PackageInfo info = HomeActivity.inspect(getPackageManager(), apk);
                packages.put(apk, info.packageName);
                imports.add(root.toPath().resolve("data/import/" + info.packageName + ".apk"));
            }
            GuestFiles.pruneImports(root.toPath(), imports);
            int copied = 0;
            for (java.util.Map.Entry<File, String> app : packages.entrySet())
                if (GuestFiles.copyImport(root.toPath(), app.getKey().toPath(), app.getValue())) ++copied;
            Log.i("ACLocal", "imports reused=" + (packages.size() - copied) + " copied=" + copied);
            if (targetPackage != null) {
                if (!targetPackage.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z0-9_]+)+") ||
                        !new File(root, "data/import/" + targetPackage + ".apk").isFile())
                    throw new IOException("application is not in the private library");
                Files.write(new File(root, "data/launch-package").toPath(),
                        targetPackage.getBytes(java.nio.charset.StandardCharsets.US_ASCII));
            }
            if (targetUrl != null) {
                android.net.Uri uri = android.net.Uri.parse(targetUrl);
                if (targetPackage == null || targetUrl.length() > 8192 ||
                        !("https".equals(uri.getScheme()) || "http".equals(uri.getScheme())) ||
                        uri.getHost() == null || uri.getHost().isEmpty() || uri.getUserInfo() != null)
                    throw new IOException("invalid browser URL");
                Files.write(new File(root, "data/launch-url").toPath(),
                        targetUrl.getBytes(java.nio.charset.StandardCharsets.UTF_8));
            }
        }
        if (activity) {
            for (String file : new String[]{"runner.apk", "target.apk"}) {
                File dest = new File(root, "data/" + file);
                String pkg = targetPackage;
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
        String prepared = "prepareMs=" + (SystemClock.elapsedRealtime() - preparing) + " isolated=" + isolated;
        Log.i("ACLocal", prepared);
        if (system) Files.write(new File(root, "data/runtime-prepare.log").toPath(),
                (runtimeStats + "\n" + prepared + "\n").getBytes(java.nio.charset.StandardCharsets.US_ASCII));
        return root;
    }
}
