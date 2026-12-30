package io.androidcontainer.localsf;

import android.app.*;
import android.os.*;
import android.view.*;
import android.view.inputmethod.*;
import java.lang.reflect.Field;
import java.util.concurrent.atomic.AtomicBoolean;
import static io.androidcontainer.input.ImeProtocol.*;

/** End-to-end fixture: standard host InputConnection -> unmodified guest WebView. */
public final class ImeCheck extends Instrumentation {
    private MainActivity activity;
    private GuestInputView view;
    private int checks;
    @Override public void onCreate(Bundle args) { super.onCreate(args); start(); }
    private static Object field(Object object, Class<?> type, String name) {
        try { Field f = type.getDeclaredField(name); f.setAccessible(true); return f.get(object); }
        catch (ReflectiveOperationException error) { throw new IllegalStateException(error); }
    }
    private GuestInputView find(View parent) {
        if (parent instanceof GuestInputView) return (GuestInputView)parent;
        if (parent instanceof ViewGroup) for (int i = 0; i < ((ViewGroup)parent).getChildCount(); ++i) {
            GuestInputView result = find(((ViewGroup)parent).getChildAt(i)); if (result != null) return result;
        }
        return null;
    }
    private int[] state() {
        int[][] result = {null};
        runOnMainSync(() -> { int[] p = (int[])field(view, GuestInputView.class, "state");
            result[0] = p == null ? null : p.clone(); });
        return result[0];
    }
    private InputConnection connection() {
        InputConnection[] result = {null};
        runOnMainSync(() -> {
            result[0] = (InputConnection)field(view, GuestInputView.class, "connection");
            if (result[0] == null) result[0] = view.onCreateInputConnection(new EditorInfo());
        });
        if (result[0] == null) throw new AssertionError("No host InputConnection");
        return result[0];
    }
    private interface Condition { boolean ready(); }
    private void await(String label, Condition condition, long ms) {
        long deadline = SystemClock.uptimeMillis() + ms;
        while (!condition.ready()) {
            if (SystemClock.uptimeMillis() >= deadline) throw new AssertionError("Timeout: " + label);
            SystemClock.sleep(100);
        }
        ++checks; android.util.Log.i("ContainerImeCheck", "PASS " + label);
    }
    private void text(String label, String expected) {
        // Read the latest guest report, never the host's optimistic Editable.
        await(label, () -> { int[] p = state(); return p != null &&
                (p[10] & SNAPSHOT) != 0 && expected.equals(io.androidcontainer.input.ImeProtocol.text(p)); }, 10000);
    }
    private void op(Runnable action) { runOnMainSync(action); }
    private static void require(boolean ok) { if (!ok) throw new AssertionError("InputConnection rejected operation"); }
    @Override public void onStart() {
        Bundle result = new Bundle(); int status = Activity.RESULT_CANCELED;
        try {
            ActivityMonitor monitor = addMonitor(MainActivity.class.getName(), null, false);
            Bundle ready = new Bundle(); ready.putString("host", "ready"); sendStatus(1, ready);
            activity = (MainActivity)waitForMonitorWithTimeout(monitor, 20000);
            if (activity == null) throw new AssertionError("Host activity not launched");
            waitForIdleSync();
            runOnMainSync(() -> view = find(activity.findViewById(android.R.id.content)));
            await("guest editor active", () -> { int[] p = state();
                return p != null && (p[10] & (ACTIVE | SNAPSHOT)) == (ACTIVE | SNAPSHOT); }, 120000);
            SystemClock.sleep(1000);
            InputConnection first = connection(); int firstEpoch = state()[2];
            op(() -> { require(first.beginBatchEdit()); require(first.setComposingText("ni", 1)); require(first.endBatchEdit()); });
            text("pinyin composition", "ni");
            op(() -> require(first.setComposingText("nihao", 1))); text("replace composition", "nihao");
            op(() -> require(first.commitText("你好", 1))); text("Chinese commit", "你好");
            op(() -> require(first.commitText("🙂", 1))); text("supplementary Unicode", "你好🙂");
            op(() -> require(first.deleteSurroundingTextInCodePoints(1, 0))); text("code-point delete", "你好");
            op(() -> require(first.setSelection(0, 1)));
            await("selection", () -> { int[] p = state(); return p[6] == 0 && p[7] == 1; }, 10000);
            op(() -> require(first.commitText("您", 1))); text("replace selection", "您好");
            op(() -> { require(first.setComposingRegion(0, 2)); require(first.setComposingText("中文", 1)); });
            text("replace composing region", "中文");
            op(() -> require(first.finishComposingText()));
            await("finish composition", () -> { int[] p = state(); return p[8] == -1 && p[9] == -1; }, 10000);
            op(() -> {
                long now = SystemClock.uptimeMillis();
                require(first.sendKeyEvent(new KeyEvent(now, now, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB, 0)));
                require(first.sendKeyEvent(new KeyEvent(now, now, KeyEvent.ACTION_UP, KeyEvent.KEYCODE_TAB, 0)));
            });
            await("focus generation changed", () -> { int[] p = state();
                return p != null && p[2] != firstEpoch && (p[10] & ACTIVE) != 0; }, 10000);
            op(() -> { if (first.commitText("STALE", 1)) throw new AssertionError("Stale connection accepted"); });
            ++checks;
            InputConnection second = connection();
            op(() -> require(second.commitText("第二框", 1))); text("second editor", "第二框");
            op(() -> require(second.deleteSurroundingText(1, 0))); text("UTF-16 delete", "第二");
            op(() -> require(second.commitText("框", 1))); text("second editor final", "第二框");
            op(() -> { require(second.setSelection(0, 3)); require(second.commitText("a".repeat(3000), 1)); });
            op(() -> require(second.commitText("b".repeat(1500), 1)));
            await("bounded surrounding window", () -> { int[] p = state();
                return p[6] == 4500 && p[7] == 4500 && p[11] > 0 && p[12] == MAX_TEXT; }, 10000);
            op(() -> require(second.setSelection(0, 0)));
            await("selection outside cached window", () -> { int[] p = state();
                return p[6] == 0 && p[7] == 0 && p[11] == 0; }, 10000);
            op(() -> require(second.deleteSurroundingText(0, 4500))); text("long editor cleared", "");
            op(() -> require(second.commitText("第二框", 1))); text("long editor restored", "第二框");
            // Give the page's independent DOM observer time to POST its final values.
            SystemClock.sleep(800);
            android.graphics.Bitmap screenshot = getUiAutomation().takeScreenshot();
            if (screenshot != null) try (java.io.FileOutputStream out =
                    getTargetContext().openFileOutput("ime-check.png", 0)) {
                screenshot.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, out); screenshot.recycle();
            }
            result.putString("result", "PASS host InputConnection to guest WebView; checks=" + checks);
            status = Activity.RESULT_OK;
        } catch (Throwable error) {
            result.putString("result", "FAIL " + error);
            android.util.Log.e("ContainerImeCheck", "failed", error);
        } finally {
            if (activity != null) runOnMainSync(() -> activity.finish());
            AtomicBoolean running = (AtomicBoolean)field(null, GuestSession.class, "running");
            long deadline = SystemClock.uptimeMillis() + 30000;
            while (running.get() && SystemClock.uptimeMillis() < deadline) SystemClock.sleep(100);
            if (running.get()) { status = Activity.RESULT_CANCELED; result.putString("cleanup", "session still running"); }
            finish(status, result);
        }
    }
}
