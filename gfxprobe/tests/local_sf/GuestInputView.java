package io.androidcontainer.localsf;

import android.content.Context;
import android.text.*;
import android.view.*;
import android.view.inputmethod.*;
import io.androidcontainer.input.ImeProtocol;
import static io.androidcontainer.input.ImeProtocol.*;

/** Host IME endpoint. The editable mirrors a bounded guest snapshot, never draws text. */
final class GuestInputView extends SurfaceView {
    private final GuestSession session;
    private final MainActivity owner;
    private int[] state;
    private Connection connection;
    private boolean active, wantsKeyboard;

    GuestInputView(MainActivity owner, GuestSession session) {
        super(owner); this.owner = owner; this.session = session;
        setFocusable(true); setFocusableInTouchMode(true);
    }
    @Override protected void onMeasure(int width, int height) {
        int w = Math.min(MeasureSpec.getSize(width), MeasureSpec.getSize(height) * 3 / 5);
        setMeasuredDimension(w, w * 5 / 3);
    }
    @Override public boolean onCheckIsTextEditor() { return active; }
    @Override public InputConnection onCreateInputConnection(EditorInfo attrs) {
        if (!active || state == null) return null;
        attrs.inputType = state[4];
        attrs.imeOptions = state[5] | EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_FLAG_NO_EXTRACT_UI;
        if ((state[10] & PASSWORD) != 0) attrs.imeOptions |= EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
        attrs.initialSelStart = state[6]; attrs.initialSelEnd = state[7];
        attrs.setInitialSurroundingSubText(ImeProtocol.text(state), state[11]);
        connection = new Connection(state[2]);
        connection.snapshot(state);
        return connection;
    }
    private InputMethodManager manager() { return getContext().getSystemService(InputMethodManager.class); }
    void receive(int[] p) {
        if (!ImeProtocol.valid(p, true)) throw new IllegalArgumentException("IME state");
        if (state != null && (p[2] < state[2] || (p[2] == state[2] && p[3] < state[3]))) return;
        boolean changed = state == null || p[2] != state[2] || p[4] != state[4] || p[5] != state[5];
        state = p; active = (p[10] & ACTIVE) != 0;
        boolean show = active && (p[10] & SHOW) != 0;
        boolean showChanged = wantsKeyboard != show; wantsKeyboard = show;
        if (!active) {
            connection = null; manager().hideSoftInputFromWindow(getWindowToken(), 0);
            manager().restartInput(this); return;
        }
        requestFocus();
        if (changed) { connection = null; manager().restartInput(this); }
        else if (connection != null && p[3] >= connection.lastSerial) connection.snapshot(p);
        if (connection == null || p[3] >= connection.lastSerial)
            manager().updateSelection(this, p[6], p[7], p[8], p[9]);
        if ((changed || showChanged) && show) post(() -> {
            if (active && wantsKeyboard && hasWindowFocus()) manager().showSoftInput(this, InputMethodManager.SHOW_IMPLICIT);
        });
        if (showChanged && !show) manager().hideSoftInputFromWindow(getWindowToken(), 0);
    }
    void releaseInput() {
        if (connection != null) connection.valid = false;
        connection = null; active = wantsKeyboard = false; state = null;
        manager().hideSoftInputFromWindow(getWindowToken(), 0);
        manager().restartInput(this);
    }
    @Override public boolean onKeyPreIme(int code, KeyEvent event) {
        if (code == KeyEvent.KEYCODE_BACK && event.getAction() == KeyEvent.ACTION_UP && wantsKeyboard && state != null) {
            session.imeCommand(owner, state[2], HIDE, 0, 0, 0, null); wantsKeyboard = false;
        }
        return super.onKeyPreIme(code, event);
    }

    private final class Connection extends BaseInputConnection {
        private final int epoch;
        private final SpannableStringBuilder editable = new SpannableStringBuilder();
        private int offset, lastSerial, batches;
        private boolean valid = true, local;
        Connection(int epoch) { super(GuestInputView.this, true); this.epoch = epoch; }
        @Override public Editable getEditable() { return editable; }
        private boolean current() {
            return valid && active && hasWindowFocus() && state != null && state[2] == epoch && connection == this;
        }
        private boolean send(int op, int a, int b, int c, CharSequence text) {
            if (!current() || (text != null && text.length() > MAX_TEXT)) return false;
            int serial = session.imeCommand(owner, epoch, op, a, b, c, text);
            if (serial == 0) return false;
            lastSerial = serial; return true;
        }
        private void local(Runnable mutation) {
            local = true; try { mutation.run(); } finally { local = false; }
        }
        void snapshot(int[] p) {
            offset = p[11];
            if ((p[10] & SNAPSHOT) != 0) {
                editable.replace(0, editable.length(), ImeProtocol.text(p));
            } else if ((p[10] & PASSWORD) != 0) {
                // No guest password characters cross this channel. Length only supports local cursor queries.
                offset = Math.max(0, Math.max(p[6], p[7]) - MAX_TEXT);
                int count = Math.min(MAX_TEXT, Math.max(0, Math.max(p[6], p[7]) - offset));
                char[] hidden = new char[count]; java.util.Arrays.fill(hidden, '•');
                editable.replace(0, editable.length(), new String(hidden));
            }
            int start = Math.max(0, Math.min(editable.length(), p[6] - offset));
            int end = Math.max(0, Math.min(editable.length(), p[7] - offset));
            Selection.setSelection(editable, start, end);
            BaseInputConnection.removeComposingSpans(editable);
            if (p[8] >= offset && p[9] >= p[8] && p[9] <= offset + editable.length())
                local(() -> super.setComposingRegion(p[8] - offset, p[9] - offset));
        }
        @Override public boolean commitText(CharSequence text, int cursor) {
            if (!send(COMMIT, cursor, 0, 0, text)) return false;
            local(() -> super.commitText(text, cursor)); return true;
        }
        @Override public boolean setComposingText(CharSequence text, int cursor) {
            if (!send(COMPOSE, cursor, 0, 0, text)) return false;
            local(() -> super.setComposingText(text, cursor)); return true;
        }
        @Override public boolean finishComposingText() {
            if (!send(FINISH, 0, 0, 0, null)) return false;
            local(() -> super.finishComposingText()); return true;
        }
        @Override public boolean deleteSurroundingText(int before, int after) {
            if (before < 0 || after < 0 || !send(DELETE, before, after, 0, null)) return false;
            local(() -> super.deleteSurroundingText(before, after)); return true;
        }
        @Override public boolean deleteSurroundingTextInCodePoints(int before, int after) {
            if (before < 0 || after < 0 || !send(DELETE_POINTS, before, after, 0, null)) return false;
            local(() -> super.deleteSurroundingTextInCodePoints(before, after)); return true;
        }
        @Override public boolean setSelection(int start, int end) {
            if (start < 0 || end < 0 || !send(SELECT, start, end, 0, null)) return false;
            if (start >= offset && end >= offset && start <= offset + editable.length() && end <= offset + editable.length())
                local(() -> super.setSelection(start - offset, end - offset));
            return true;
        }
        @Override public boolean setComposingRegion(int start, int end) {
            if (start < 0 || end < 0 || !send(REGION, start, end, 0, null)) return false;
            if (start >= offset && end >= offset && start <= offset + editable.length() && end <= offset + editable.length())
                local(() -> super.setComposingRegion(start - offset, end - offset));
            return true;
        }
        @Override public boolean performEditorAction(int action) { return send(ACTION, action, 0, 0, null); }
        @Override public boolean beginBatchEdit() {
            if (local) return true;
            if (batches >= 32 || !send(BEGIN, 0, 0, 0, null)) return false;
            ++batches; return true;
        }
        @Override public boolean endBatchEdit() {
            if (local) return true;
            if (batches <= 0 || !send(END, 0, 0, 0, null)) return false;
            --batches; return true;
        }
        @Override public boolean sendKeyEvent(KeyEvent event) {
            return event != null && send(KEY, event.getAction(), event.getKeyCode(), event.getMetaState(), null);
        }
        @Override public ExtractedText getExtractedText(ExtractedTextRequest request, int flags) {
            if (!current() || (state[10] & PASSWORD) != 0) return null;
            ExtractedText result = new ExtractedText(); result.text = editable.toString();
            result.startOffset = offset; result.partialStartOffset = result.partialEndOffset = -1;
            result.selectionStart = Selection.getSelectionStart(editable);
            result.selectionEnd = Selection.getSelectionEnd(editable);
            return result;
        }
        @Override public SurroundingText getSurroundingText(int before, int after, int flags) {
            if (!current()) return null;
            SurroundingText text = super.getSurroundingText(before, after, flags);
            return text == null ? null : new SurroundingText(text.getText(), text.getSelectionStart(),
                    text.getSelectionEnd(), text.getOffset() + offset);
        }
        @Override public void closeConnection() {
            // A delayed close from the previous host editor must not finish a new guest composition.
            while (batches > 0 && current()) { if (!endBatchEdit()) break; }
            if (current()) send(FINISH, 0, 0, 0, null);
            valid = false;
        }
    }
}
