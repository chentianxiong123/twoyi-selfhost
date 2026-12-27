package io.androidcontainer.runtime;

import android.content.res.Configuration;
import android.graphics.Rect;
import android.os.IBinder;
import android.os.IInterface;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceControl;
import android.view.View;
import android.view.WindowManager.LayoutParams;
import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.Map;

import static io.androidcontainer.runtime.Launcher.*;

/** Guest subwindows on the same display and compositor as the activity root. */
final class LocalWindows {
    private final Map<IBinder, Panel> panels = new LinkedHashMap<>();
    private final View activityRoot;
    private final Object manager, layout, insets, requestedInsets;
    private final Rect bounds, safe = new Rect();
    private final int windowingMode;
    private int nextLayer = 1;
    private Panel gesture;
    private boolean swallowGesture;

    private static final class Panel {
        final Object window;
        final LayoutParams attrs = new LayoutParams();
        final Rect frame = new Rect();
        final Rect surfaceInsets;
        final int layer;
        SurfaceControl leash;
        Object inputPeer;
        boolean visible;

        Panel(Object window, LayoutParams attrs, int layer) throws Exception {
            this.window = window;
            this.attrs.copyFrom(attrs);
            surfaceInsets = (Rect)get(this.attrs,"surfaceInsets");
            this.layer = layer;
        }
        View view() throws Exception {
            Object root = ((WeakReference<?>)get(window,"mViewAncestor")).get();
            return root == null ? null : (View)call(root,"getView");
        }
    }

    LocalWindows(View activityRoot, Configuration config, Object manager) throws Exception {
        this.activityRoot = activityRoot;
        this.manager = manager;
        Object windowConfig = get(config,"windowConfiguration");
        bounds = new Rect((Rect)call(windowConfig,"getBounds"));
        windowingMode = (int)call(windowConfig,"getWindowingMode");
        layout = create("view.WindowLayout");
        insets = create("view.InsetsState");
        requestedInsets = create("view.InsetsVisibilities");
        call(insets,"setDisplayFrame",bounds);
        call(insets,"getDisplayCutoutSafe",safe);
    }

    private static IBinder token(Object window) { return ((IInterface)window).asBinder(); }
    private static int flag(String name) throws Exception { return (int)get(type("view.WindowManagerGlobal"),name); }

    private int add(String method, Object[] args) throws Exception {
        LayoutParams attrs = (LayoutParams)args[1];
        if (attrs.type < LayoutParams.FIRST_SUB_WINDOW || attrs.type > LayoutParams.LAST_SUB_WINDOW)
            return flag("ADD_INVALID_TYPE");
        if (attrs.token == null || (attrs.token != activityRoot.getWindowToken() && !panels.containsKey(attrs.token)))
            return flag("ADD_BAD_SUBWINDOW_TOKEN");
        IBinder key = token(args[0]);
        if (panels.containsKey(key)) return flag("ADD_DUPLICATE_ADD");
        Panel panel = new Panel(args[0],attrs,nextLayer++);
        panels.put(key,panel);
        try {
            int result = (int)call(manager,method,args);
            if (result < 0) { panels.remove(key); return result; }
            int insetsIndex = method.equals("addToDisplayAsUser") ? 7 : 6;
            if (method.equals("addToDisplayWithoutInputChannel")) insetsIndex = 4;
            call(args[insetsIndex],"set",insets);
            // BLAST owns the buffer transform. Position a separate parent so
            // the first queued buffer cannot reset the window to (0,0).
            SurfaceControl.Builder builder = new SurfaceControl.Builder()
                    .setParent((SurfaceControl)get(manager,"mRootSurface")).setName("Local panel");
            call(builder,"setContainerLayer");
            panel.leash = builder.build();
            SurfaceControl surface = (SurfaceControl)call(manager,"getSurfaceControl",panel.window);
            try (SurfaceControl.Transaction tx = new SurfaceControl.Transaction()) {
                tx.reparent(surface,panel.leash).setLayer(panel.leash,panel.layer).apply();
            }
            panel.visible = (int)args[2] == View.VISIBLE;
            System.err.println("LocalWindows: added " + attrs.getTitle());
            return result;
        } catch (Exception ex) {
            panels.remove(key);
            if (panel.inputPeer != null) call(panel.inputPeer,"dispose");
            throw ex;
        }
    }

    private int layout(Object[] args, boolean sync) throws Exception {
        Panel panel = panels.get(token(args[0]));
        if (panel == null) throw new IllegalStateException("Unknown guest panel");
        if (args[1] != null) panel.attrs.copyFrom((LayoutParams)args[1]);
        Object frames = sync ? args[8] : create("window.ClientWindowFrames");
        int result = 0;
        if (sync) result = (int)call(manager,"relayout",args);
        call(layout,"computeFrames",panel.attrs,insets,safe,bounds,windowingMode,
                (int)args[2],(int)args[3],requestedInsets,1f,frames);
        Rect frame = (Rect)get(frames,"frame");
        boolean changed = !panel.frame.equals(frame);
        panel.frame.set(frame);
        panel.visible = (int)args[4] == View.VISIBLE && !frame.isEmpty();
        if (sync) call(args[11],"set",insets);
        try (SurfaceControl.Transaction tx = new SurfaceControl.Transaction()) {
            tx.setPosition(panel.leash,frame.left-panel.surfaceInsets.left,
                    frame.top-panel.surfaceInsets.top).setVisibility(panel.leash,panel.visible).apply();
        }
        if (changed) System.err.println("LocalWindows: layout " + panel.attrs.getTitle() + " " + frame.toShortString());
        return result;
    }

    Object invoke(String method, Object[] args) throws Exception {
        switch (method) {
            case "addToDisplay": case "addToDisplayAsUser": case "addToDisplayWithoutInputChannel":
                return add(method,args);
            case "relayout": return layout(args,true);
            case "relayoutAsync": layout(args,false); return null;
            case "grantInputChannel":
                // ViewRootImpl expects a real channel for normal windows. The peer stays
                // local; dispatch comes from the container's existing private event stream.
                Panel panel = panels.get(token(args[2]));
                Object[] channels = (Object[])call(type("view.InputChannel"),"openInputChannelPair",args[8]);
                try {
                    call(channels[1],"copyTo",args[9]);
                    panel.inputPeer = channels[0];
                } finally {
                    call(channels[1],"dispose");
                    if (panel.inputPeer == null) call(channels[0],"dispose");
                }
                return null;
            case "updateInputChannel": return null;
            case "remove":
                Panel removed = panels.remove(token(args[0]));
                // WindowlessWindowManager calls back into its real session
                // (this proxy) before releasing the BLAST layer.
                if (removed == null) return null;
                try { return call(manager,method,args); }
                finally {
                    try (SurfaceControl.Transaction tx = new SurfaceControl.Transaction()) {
                        tx.reparent(removed.leash,null).apply();
                    }
                    removed.leash.release();
                    if (removed.inputPeer != null) call(removed.inputPeer,"dispose");
                    System.err.println("LocalWindows: removed " + removed.attrs.getTitle());
                }
            case "finishDrawing":
                if (args[1] != null) ((SurfaceControl.Transaction)args[1]).apply();
                return null;
            default: return call(manager,method,args);
        }
    }

    private ArrayList<Panel> topFirst() {
        ArrayList<Panel> ordered = new ArrayList<>(panels.values());
        java.util.Collections.reverse(ordered);
        return ordered;
    }

    boolean back(long now) throws Exception {
        for (Panel panel : topFirst()) {
            if (!panel.visible || (panel.attrs.flags & LayoutParams.FLAG_NOT_FOCUSABLE) != 0) continue;
            View view = panel.view();
            if (view == null) continue;
            view.dispatchKeyEvent(new KeyEvent(now,now,KeyEvent.ACTION_DOWN,KeyEvent.KEYCODE_BACK,0));
            view.dispatchKeyEvent(new KeyEvent(now,now,KeyEvent.ACTION_UP,KeyEvent.KEYCODE_BACK,0));
            return true;
        }
        return false;
    }

    boolean dispatch(MotionEvent event) throws Exception {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            gesture = null;
            swallowGesture = false;
            for (Panel panel : topFirst()) {
                if (!panel.visible || (panel.attrs.flags & LayoutParams.FLAG_NOT_TOUCHABLE) != 0) continue;
                View view = panel.view();
                if (view == null) continue;
                if (panel.frame.contains((int)event.getX(),(int)event.getY()) ||
                        (panel.attrs.flags & (LayoutParams.FLAG_NOT_FOCUSABLE | LayoutParams.FLAG_NOT_TOUCH_MODAL)) == 0) {
                    gesture = panel;
                    swallowGesture = true;
                    break;
                }
                if ((panel.attrs.flags & LayoutParams.FLAG_WATCH_OUTSIDE_TOUCH) != 0)
                    deliver(panel,view,event,MotionEvent.ACTION_OUTSIDE);
            }
        }
        boolean handled = swallowGesture;
        if (gesture != null && panels.containsKey(token(gesture.window))) {
            View view = gesture.view();
            if (view != null) deliver(gesture,view,event,action);
        }
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
            gesture = null;
            swallowGesture = false;
        }
        return handled;
    }

    private static void deliver(Panel panel, View view, MotionEvent source, int action) {
        MotionEvent event = MotionEvent.obtain(source);
        try {
            event.setAction(action);
            // View coordinates exclude the shadow insets of the backing surface.
            event.offsetLocation(-panel.frame.left,-panel.frame.top);
            view.dispatchTouchEvent(event);
        } finally { event.recycle(); }
    }
}
