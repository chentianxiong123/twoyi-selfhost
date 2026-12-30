package com.android.quickstep;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.ComponentName;
import android.content.Intent;
import android.graphics.Color;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Parcel;
import android.util.Log;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import java.lang.ref.WeakReference;
import java.lang.reflect.InvocationTargetException;
import java.util.List;

/** Shows real guest task IDs and restores their existing Activity stacks. */
public final class RecentsActivity extends Activity {
    private static WeakReference<RecentsActivity> visible = new WeakReference<>(null);
    public static boolean hide() {
        RecentsActivity page = visible.get();
        if (page == null) return false;
        page.finish(); return true;
    }
    @Override public void onCreate(Bundle state) { super.onCreate(state); }
    @Override protected void onResume() {
        super.onResume(); visible = new WeakReference<>(this); refresh();
    }
    @Override protected void onPause() {
        if (visible.get() == this) visible.clear();
        super.onPause();
    }
    @SuppressWarnings("unchecked") private void refresh() {
        LinearLayout rows = new LinearLayout(this);
        rows.setOrientation(LinearLayout.VERTICAL); rows.setPadding(24, 24, 24, 24);
        rows.setBackgroundColor(Color.rgb(16, 27, 43));
        TextView title = new TextView(this); title.setText("最近任务"); title.setTextSize(26);
        title.setTextColor(Color.WHITE); rows.addView(title);
        int count = 0;
        try {
            // Framework recognizes this preinstalled recents package. Use its
            // public wrapper, retaining the normal target-SDK hidden-API policy.
            List<ActivityManager.RecentTaskInfo> recent = getSystemService(ActivityManager.class).getRecentTasks(24, 0);
            for (ActivityManager.RecentTaskInfo task : recent) {
                ComponentName component = task.baseIntent.getComponent();
                if (component == null || task.taskId < 0 ||
                        "io.androidcontainer.home".equals(component.getPackageName()) ||
                        getPackageName().equals(component.getPackageName()) ||
                        getPackageManager().getLaunchIntentForPackage(component.getPackageName()) == null) continue;
                String label = getPackageManager().getApplicationLabel(getPackageManager()
                        .getApplicationInfo(component.getPackageName(), 0)).toString();
                LinearLayout entry = new LinearLayout(this);
                Button restore = new Button(this); restore.setAllCaps(false);
                restore.setText(label + "\n" + component.getPackageName());
                restore.setOnClickListener(view -> restore(task.taskId));
                entry.addView(restore, new LinearLayout.LayoutParams(0, -2, 1));
                Button remove = new Button(this); remove.setText("关闭");
                remove.setOnClickListener(view -> remove(task.taskId)); entry.addView(remove);
                rows.addView(entry);
                Log.i("ContainerRecents", "entry=" + count++ + " task=" + task.taskId + " package=" + component.getPackageName());
            }
            Log.i("ContainerRecents", "listed=" + count);
        } catch (Exception e) { fail(e); }
        if (count == 0) {
            TextView empty = new TextView(this); empty.setText("暂无最近任务");
            empty.setTextColor(Color.WHITE); empty.setTextSize(20); rows.addView(empty);
        }
        Button home = new Button(this); home.setText("返回桌面");
        home.setOnClickListener(view -> {
            startActivity(new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_HOME)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)); finish();
        }); rows.addView(home);
        ScrollView page = new ScrollView(this); page.setFillViewport(true); page.addView(rows); setContentView(page);
    }
    private void restore(int id) {
        try {
            getSystemService(ActivityManager.class).moveTaskToFront(id, 0);
            Log.i("ContainerRecents", "restored task=" + id); finish();
        } catch (Exception e) { fail(e); }
    }
    private void remove(int id) {
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            IBinder service = (IBinder) Class.forName("android.os.ServiceManager")
                    .getMethod("getService", String.class).invoke(null, "container.desktop_tasks");
            if (service == null) throw new IllegalStateException("Guest desktop service unavailable");
            data.writeInterfaceToken("io.androidcontainer.IDesktopTasks"); data.writeInt(id);
            if (!service.transact(IBinder.FIRST_CALL_TRANSACTION, data, reply, 0))
                throw new IllegalStateException("Unsupported guest task request");
            reply.readException();
            if (reply.readInt() != 1 || reply.dataAvail() != 0)
                throw new IllegalStateException("Guest task no longer exists");
            Log.i("ContainerRecents", "removed task=" + id); refresh();
        } catch (Exception e) { fail(e); }
        finally { data.recycle(); reply.recycle(); }
    }
    private void fail(Exception error) {
        Throwable cause = error instanceof InvocationTargetException ? ((InvocationTargetException)error).getCause() : error;
        Log.e("ContainerRecents", "Guest task operation failed", cause);
        Toast.makeText(this, "无法访问客体任务，请返回后重试", Toast.LENGTH_LONG).show();
    }
}
