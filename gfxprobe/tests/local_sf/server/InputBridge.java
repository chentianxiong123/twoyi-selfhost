package io.androidcontainer.server;

import android.os.SystemClock;
import android.os.IBinder;
import android.os.PowerManager;
import android.content.Context;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.MotionEvent;
import java.lang.reflect.Method;
import java.io.FileOutputStream;

/** Private inherited host channel -> the real guest InputDispatcher. */
final class InputBridge implements Runnable {
    private static native int[] receiveStep();
    private static native boolean markReady();
    private static native boolean openChannel();
    static native boolean reportIme(int[] state);
    private static native void closeChannel();
    private Object manager, windows;
    private Method inject, display, syncWindows;
    private long downTime;
    private int sequence;
    private boolean dumped;
    private PowerManager.WakeLock visible;
    private long preparing, checkpoint;

    private void prepared(String phase) {
        long now = SystemClock.uptimeMillis();
        System.err.println("ContainerInput: startup phase=" + phase + " uptimeMs=" + now
                + " elapsedMs=" + (now - preparing) + " deltaMs=" + (now - checkpoint));
        checkpoint = now;
    }

    private void dumpFailure() throws Exception {
        if (dumped) return;
        dumped = true;
        Method service = Class.forName("android.os.ServiceManager").getMethod("getService", String.class);
        for (String name : new String[]{"input", "window"}) {
            IBinder binder = (IBinder) service.invoke(null, name);
            try (FileOutputStream out = new FileOutputStream("/data/" + name + "-failure.txt")) {
                binder.dump(out.getFD(), new String[]{"-a"});
            }
        }
    }

    static void start() {
        Thread thread = new Thread(new InputBridge(), "ContainerInput");
        thread.setDaemon(true);
        thread.start();
    }

    private boolean send(InputEvent event) throws ReflectiveOperationException {
        display.invoke(event, 0);
        // WAIT_FOR_FINISH: preserve input order while the host render loop keeps
        // servicing SF/HWC. No app View is called directly by this bridge.
        return (Boolean) inject.invoke(manager, event, 2);
    }

    private void prepare() throws Exception {
        preparing = checkpoint = SystemClock.uptimeMillis();
        if (!openChannel()) throw new IllegalStateException("host input channel unavailable");
        Method service = Class.forName("android.os.ServiceManager").getMethod("getService", String.class);
        long deadline = SystemClock.uptimeMillis() + 90000;
        while (service.invoke(null, "window") == null || service.invoke(null, "input") == null) {
            if (SystemClock.uptimeMillis() >= deadline) throw new IllegalStateException("input services unavailable");
            SystemClock.sleep(100);
        }
        prepared("services");
        windows = Class.forName("android.view.WindowManagerGlobal")
                .getMethod("getWindowManagerService").invoke(null);
        syncWindows = Class.forName("android.view.IWindowManager")
                .getMethod("syncInputTransactions", boolean.class);
        boolean desktop = new java.io.File("/data/desktop-mode").isFile();
        // The full desktop uses the authenticated per-process codec for both
        // application and SystemServer producers. Keep the existing minimal
        // session configuration available while validating those system paths.
        Class.forName("com.android.server.wm.WindowManagerService")
                .getMethod("setTaskSnapshotEnabled", boolean.class).invoke(windows, desktop);
        java.lang.reflect.Field transitions = windows.getClass().getDeclaredField("mDisableTransitionAnimation");
        transitions.setAccessible(true);
        transitions.setBoolean(windows, !desktop);
        Class<?> thread = Class.forName("android.app.ActivityThread");
        Object current = thread.getMethod("currentActivityThread").invoke(null);
        Context context = (Context) thread.getMethod("getSystemContext").invoke(current);
        if (desktop) {
            // This container has no SetupWizard. Provision only its own guest
            // SettingsProvider so SystemUI can expose navigation and the shade.
            if ((!"1".equals(android.provider.Settings.Global.getString(context.getContentResolver(), "device_provisioned")) &&
                    !android.provider.Settings.Global.putString(context.getContentResolver(), "device_provisioned", "1")) ||
                    (!"1".equals(android.provider.Settings.Secure.getString(context.getContentResolver(), "user_setup_complete")) &&
                    !android.provider.Settings.Secure.putString(context.getContentResolver(), "user_setup_complete", "1")))
                throw new IllegalStateException("Guest desktop provisioning failed");
        }
        visible = context.getSystemService(PowerManager.class).newWakeLock(
                PowerManager.SCREEN_BRIGHT_WAKE_LOCK, "AndroidContainer:display");
        visible.acquire();
        Class<?> input = Class.forName("android.hardware.input.InputManager");
        manager = input.getMethod("getInstance").invoke(null);
        inject = input.getMethod("injectInputEvent", InputEvent.class, int.class);
        display = InputEvent.class.getDeclaredMethod("setDisplayId", int.class);
        display.setAccessible(true);
        Method property = Class.forName("android.os.SystemProperties")
                .getMethod("get", String.class, String.class);
        prepared("configured");
        while (!"1".equals(property.invoke(null, "sys.boot_completed", "0"))) {
            if (SystemClock.uptimeMillis() >= deadline) throw new IllegalStateException("system boot incomplete");
            SystemClock.sleep(100);
        }
        prepared("boot-completed");
        AppImports.install(context);
        prepared("imports");
        ImeBridge.prepare(context);
        prepared("ime");
        AppImports.launch(context);
        prepared("launch");
        // Refresh real input windows without waiting for every desktop/app
        // animation to end. Live touch must remain usable during transitions.
        syncWindows.invoke(windows, false);
        prepared("input-synced");
        if (!markReady()) throw new IllegalStateException("host input channel closed");
        System.err.println("ContainerInput: ready display=0 snapshots=" + (desktop ? "enabled" : "disabled")
                + " transitions=" + (desktop ? "enabled" : "disabled"));
    }

    @Override public void run() {
        try {
            prepare();
            int[] step;
            while ((step = receiveStep()) != null) {
                if (step.length >= io.androidcontainer.input.ImeProtocol.HEADER) {
                    ImeBridge.command(step);
                    continue;
                }
                if (step[0] <= sequence) throw new IllegalStateException("input sequence");
                sequence = step[0];
                if (step[1] == 1 || step[1] == 5) syncWindows.invoke(windows, false);
                long now = SystemClock.uptimeMillis();
                boolean accepted;
                if (step[1] == 5) {
                    accepted = send(new KeyEvent(now, now, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BACK,
                            0, 0, KeyCharacterMap.VIRTUAL_KEYBOARD, 0, KeyEvent.FLAG_FROM_SYSTEM, InputDevice.SOURCE_KEYBOARD));
                    accepted &= send(new KeyEvent(now, SystemClock.uptimeMillis(), KeyEvent.ACTION_UP,
                            KeyEvent.KEYCODE_BACK, 0, 0, KeyCharacterMap.VIRTUAL_KEYBOARD, 0,
                            KeyEvent.FLAG_FROM_SYSTEM, InputDevice.SOURCE_KEYBOARD));
                } else {
                    int action = step[1] - 1;
                    if (action == MotionEvent.ACTION_DOWN) downTime = now;
                    if (downTime == 0) throw new IllegalStateException("touch without DOWN");
                    MotionEvent event = MotionEvent.obtain(downTime, now, action, step[2], step[3], 0);
                    event.setSource(InputDevice.SOURCE_TOUCHSCREEN);
                    try { accepted = send(event); } finally { event.recycle(); }
                    if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) downTime = 0;
                }
                System.err.println("ContainerInput: seq=" + sequence + " action=" + step[1]
                        + " x=" + step[2] + " y=" + step[3] + " accepted=" + accepted);
                if (!accepted) dumpFailure();
            }
            System.err.println("ContainerInput: channel closed");
        } catch (Throwable error) {
            System.err.println("ContainerInput: failed");
            error.printStackTrace();
            GuestDiagnostics.snapshot("/data/boot-failure.log", error);
        } finally {
            closeChannel();
            if (visible != null && visible.isHeld()) visible.release();
        }
    }
}
