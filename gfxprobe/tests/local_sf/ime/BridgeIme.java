package io.androidcontainer.ime;

import android.inputmethodservice.InputMethodService;
import android.os.*;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.inputmethod.*;
import io.androidcontainer.input.ImeProtocol;
import static io.androidcontainer.input.ImeProtocol.*;

/** Standard guest IME; the host owns the keyboard UI. No target View/APK hooks. */
public final class BridgeIme extends InputMethodService {
    private final Handler main = new Handler(Looper.getMainLooper());
    private IBinder broker;
    private int epoch, limit, serial, selStart, selEnd, compStart = -1, compEnd = -1, batch;
    private boolean active, shown;
    private EditorInfo editor;
    private final Runnable publish = this::report;
    private final Binder endpoint = new Binder() {
        @Override protected boolean onTransact(int code, Parcel in, Parcel out, int flags) throws RemoteException {
            if (code != COMMAND) return super.onTransact(code, in, out, flags);
            in.enforceInterface(TOKEN);
            if (Binder.getCallingUid() != 1000) throw new SecurityException("SystemServer only");
            int[] p = in.createIntArray();
            if (!ImeProtocol.valid(p, false) || in.dataAvail() != 0) throw new IllegalArgumentException("IME command");
            main.post(() -> apply(p));
            if (out != null) out.writeNoException();
            return true;
        }
    };

    @Override public void onCreate() {
        super.onCreate();
        try {
            broker = (IBinder)Class.forName("android.os.ServiceManager").getMethod("getService", String.class)
                    .invoke(null, SERVICE);
            if (broker == null) throw new IllegalStateException("No session IME broker");
            Parcel in = Parcel.obtain(), out = Parcel.obtain();
            try {
                in.writeInterfaceToken(TOKEN); in.writeStrongBinder(endpoint);
                if (!broker.transact(REGISTER, in, out, 0)) throw new IllegalStateException("IME registration");
                out.readException();
                epoch = out.readInt(); limit = epoch + 65535;
            } finally { in.recycle(); out.recycle(); }
        } catch (Exception error) { throw new IllegalStateException("Guest IME unavailable", error); }
    }

    private boolean password() {
        int variation = editor == null ? 0 : editor.inputType & (InputType.TYPE_MASK_CLASS | InputType.TYPE_MASK_VARIATION);
        return variation == (InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD) ||
                variation == (InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_WEB_PASSWORD) ||
                variation == (InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD) ||
                variation == (InputType.TYPE_CLASS_NUMBER | InputType.TYPE_NUMBER_VARIATION_PASSWORD);
    }

    @Override public void onStartInput(EditorInfo info, boolean restarting) {
        super.onStartInput(info, restarting);
        if (++epoch >= limit) throw new IllegalStateException("IME focus budget exhausted");
        editor = info; active = info.inputType != InputType.TYPE_NULL; serial = batch = 0;
        selStart = info.initialSelStart; selEnd = info.initialSelEnd;
        compStart = compEnd = -1;
        schedule();
    }
    @Override public void onFinishInput() {
        InputConnection ic = getCurrentInputConnection();
        while (batch > 0) { if (ic != null) ic.endBatchEdit(); --batch; }
        super.onFinishInput();
        active = shown = false; batch = 0;
        schedule();
    }
    @Override public boolean onShowInputRequested(int flags, boolean changed) {
        shown = true; schedule();
        return false; // No second keyboard window inside the guest display.
    }
    @Override public boolean onEvaluateInputViewShown() { return false; }
    @Override public boolean onEvaluateFullscreenMode() { return false; }
    @Override public void onUpdateSelection(int oldStart, int oldEnd, int start, int end, int cs, int ce) {
        super.onUpdateSelection(oldStart, oldEnd, start, end, cs, ce);
        selStart = start; selEnd = end; compStart = cs; compEnd = ce; schedule();
    }
    @Override public void onUpdateExtractedText(int token, ExtractedText text) { schedule(); }
    private void schedule() { main.removeCallbacks(publish); main.postDelayed(publish, 20); }

    private void report() {
        if (broker == null || epoch <= 0) return;
        String text = ""; int offset = 0; boolean snapshot = false;
        InputConnection ic = getCurrentInputConnection();
        if (active && ic != null && !password() && batch == 0) {
            ExtractedTextRequest request = new ExtractedTextRequest();
            request.token = epoch; request.hintMaxChars = MAX_TEXT; request.hintMaxLines = 20;
            ExtractedText value = ic.getExtractedText(request, InputConnection.GET_EXTRACTED_TEXT_MONITOR);
            if (value != null && value.text != null && value.startOffset >= 0) {
                offset = value.startOffset; selStart = offset + value.selectionStart; selEnd = offset + value.selectionEnd;
                int start = Math.max(0, Math.min(value.selectionStart, value.selectionEnd) - MAX_TEXT / 2);
                start = Math.min(start, Math.max(0, value.text.length() - MAX_TEXT));
                if (start > 0 && Character.isLowSurrogate(value.text.charAt(start))) ++start;
                int end = Math.min(value.text.length(), start + MAX_TEXT);
                if (end < value.text.length() && end > start && Character.isHighSurrogate(value.text.charAt(end - 1))) --end;
                text = value.text.subSequence(start, end).toString(); offset += start; snapshot = true;
            }
        }
        int[] p = packet(STATE, epoch, serial, editor == null ? 0 : editor.inputType,
                editor == null ? 0 : editor.imeOptions, text);
        p[6] = selStart; p[7] = selEnd; p[8] = compStart; p[9] = compEnd;
        p[10] = (active ? ACTIVE : 0) | (shown ? SHOW : 0) | (password() ? PASSWORD : 0) | (snapshot ? SNAPSHOT : 0);
        p[11] = offset;
        Parcel in = Parcel.obtain(), out = Parcel.obtain();
        try {
            in.writeInterfaceToken(TOKEN); in.writeIntArray(p);
            if (!broker.transact(REPORT, in, out, 0)) throw new IllegalStateException("IME report");
            out.readException();
        } catch (RemoteException error) { broker = null; stopSelf(); }
        finally { in.recycle(); out.recycle(); }
    }

    private void apply(int[] p) {
        InputConnection ic = getCurrentInputConnection();
        if (!active || ic == null || p[2] != epoch || p[3] <= serial) {
            android.util.Log.i("ContainerIme", "rejected stale/inactive input epoch=" + p[2]); return;
        }
        serial = p[3]; boolean ok;
        switch (p[1]) {
            case COMMIT: ok = ic.commitText(text(p), p[4]); break;
            case COMPOSE: ok = ic.setComposingText(text(p), p[4]); break;
            case FINISH: ok = ic.finishComposingText(); break;
            case DELETE: ok = p[4] >= 0 && p[5] >= 0 && ic.deleteSurroundingText(p[4], p[5]); break;
            case DELETE_POINTS: ok = p[4] >= 0 && p[5] >= 0 && ic.deleteSurroundingTextInCodePoints(p[4], p[5]); break;
            case SELECT: ok = p[4] >= 0 && p[5] >= 0 && ic.setSelection(p[4], p[5]); break;
            case REGION: ok = p[4] >= 0 && p[5] >= 0 && ic.setComposingRegion(p[4], p[5]); break;
            case ACTION: ok = ic.performEditorAction(p[4]); break;
            case KEY:
                long now = SystemClock.uptimeMillis();
                ok = (p[4] == KeyEvent.ACTION_DOWN || p[4] == KeyEvent.ACTION_UP) &&
                        p[5] >= 0 && p[5] <= KeyEvent.getMaxKeyCode() &&
                        ic.sendKeyEvent(new KeyEvent(now, now, p[4], p[5], 0, p[6])); break;
            case BEGIN: ok = batch < 32 && ic.beginBatchEdit(); if (ok) ++batch; break;
            case END: ok = batch > 0; if (ok) { ic.endBatchEdit(); --batch; } break;
            case HIDE:
                while (batch > 0) { ic.endBatchEdit(); --batch; }
                ic.finishComposingText(); shown = false; ok = true; break;
            default: ok = false;
        }
        android.util.Log.i("ContainerIme", "op=" + p[1] + " epoch=" + epoch + " serial=" + serial + " accepted=" + ok);
        if (batch == 0) schedule();
    }
    @Override public void onDestroy() {
        active = shown = false; main.removeCallbacks(publish); report(); broker = null;
        super.onDestroy();
    }
}
