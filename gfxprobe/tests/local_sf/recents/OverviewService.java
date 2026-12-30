package io.androidcontainer.recents;

import android.app.Service;
import android.content.Intent;
import android.graphics.Region;
import android.os.Binder;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Parcel;
import android.os.RemoteException;
import android.util.Log;
import android.view.SurfaceControl;
import com.android.systemui.shared.recents.IOverviewProxy;
import com.android.quickstep.RecentsActivity;

/** API-33 Quickstep forward contract, with our own task UI and no launcher engine. */
public final class OverviewService extends Service {
    private final Handler ui = new Handler(Looper.getMainLooper());
    private int systemUi = -1;
    private final IOverviewProxy.Stub bridge = new IOverviewProxy.Stub() {
        @Override public boolean onTransact(int code, Parcel in, Parcel out, int flags) throws RemoteException {
            if (code >= IBinder.FIRST_CALL_TRANSACTION && code <= IBinder.LAST_CALL_TRANSACTION &&
                    Binder.getCallingUid() != systemUi) throw new SecurityException("Only guest SystemUI may control overview");
            return super.onTransact(code, in, out, flags);
        }
        @Override public void onOverviewToggle() { ui.post(() -> show(true)); }
        @Override public void onOverviewShown(boolean altTab) { ui.post(() -> show(false)); }
        @Override public void onOverviewHidden(boolean altTab, boolean home) {
            ui.post(RecentsActivity::hide);
        }
        @Override public void onInitialize(Bundle params) { Log.i("ContainerRecents", "SystemUI overview connected"); }
        @Override public void onActiveNavBarRegionChanges(Region region) {}
        @Override public void onAssistantAvailable(boolean available, boolean longPressHome) {}
        @Override public void onAssistantVisibilityChanged(float visibility) {}
        @Override public void onSystemUiStateChanged(int state) {}
        @Override public void onRotationProposal(int rotation, boolean valid) {}
        @Override public void disable(int display, int first, int second, boolean animate) {}
        @Override public void onSystemBarAttributesChanged(int display, int behavior) {}
        @Override public void onScreenTurnedOn() {}
        @Override public void onNavButtonsDarkIntensityChanged(float intensity) {}
        @Override public void onScreenTurningOn() {}
        @Override public void onScreenTurningOff() {}
        @Override public void enterStageSplitFromRunningApp(boolean leftOrTop) {}
        @Override public void onNavigationBarSurface(SurfaceControl surface) {
            // We use the real SystemUI three-button bar, never its surface.
            if (surface != null) surface.release();
        }
    };
    @Override public void onCreate() {
        super.onCreate();
        try { systemUi = getPackageManager().getApplicationInfo("com.android.systemui", 0).uid; }
        catch (android.content.pm.PackageManager.NameNotFoundException e) { throw new IllegalStateException(e); }
    }
    @Override public IBinder onBind(Intent intent) {
        return "android.intent.action.QUICKSTEP_SERVICE".equals(intent.getAction()) ? bridge : null;
    }
    private void show(boolean toggle) {
        if (toggle && RecentsActivity.hide()) return;
        startActivity(new Intent(this, RecentsActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
    }
}
