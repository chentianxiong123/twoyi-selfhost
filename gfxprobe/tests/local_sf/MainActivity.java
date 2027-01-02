package io.androidcontainer.localsf;

import android.app.Activity;
import android.os.Bundle;
import android.view.*;
import android.widget.FrameLayout;
import java.io.*;
import java.util.zip.ZipFile;

/** A replaceable display and input endpoint for a single guest session. */
public final class MainActivity extends Activity implements SurfaceHolder.Callback {
    private GuestSession session;
    private GuestInputView view;
    private android.widget.TextView loading;
    private boolean activity;
    private long generation;

    @Override public void onBackPressed() {
        if (session == null || !session.back(this)) super.onBackPressed();
    }

    @Override public void onCreate(Bundle b) {
        super.onCreate(b);
        boolean live = false;
        boolean system = getIntent().getBooleanExtra("system", false);
        if (system && (!getIntent().getBooleanExtra("nativeBinder", true) ||
                !getIntent().getBooleanExtra("nativeDns", true))) {
            android.widget.Toast.makeText(this, "旧兼容运行时已移除，请使用默认容器", android.widget.Toast.LENGTH_LONG).show();
            finish();
            return;
        }
        if (system) activity = live = true;
        else if (android.content.Intent.ACTION_MAIN.equals(getIntent().getAction())) {
            try (ZipFile archive = new ZipFile(new File(getFilesDir(), "local-sf.zip"))) {
                live = archive.getEntry("data/sketch.apk") != null;
                activity = archive.getEntry("system/framework/framework-res.apk") != null;
            } catch (IOException e) {
                android.widget.Toast.makeText(this, "请先准备客体运行文件", android.widget.Toast.LENGTH_LONG).show();
                finish();
                return;
            }
        } else live = getIntent().getBooleanExtra("live", false);
        if (getIntent().getBooleanExtra("activity", false)) activity = live = true;

        if (system || !live || getIntent().getBooleanExtra("verify",false)) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        session = (GuestSession)getLastNonConfigurationInstance();
        if (session == null) session = new GuestSession(this, live, activity);
        getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        view = new GuestInputView(this, session);
        view.setOnTouchListener(session::touch);
        FrameLayout frame = new FrameLayout(this);
        frame.addView(view, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        if (activity) {
            loading = new android.widget.TextView(this);
            loading.setText(system ? "正在启动 Android…" : "正在启动应用…");
            loading.setGravity(Gravity.CENTER);
            loading.setTextSize(18);
            loading.setTextColor(0xffa1dece);
            loading.setBackgroundColor(0xff10242b);
            loading.setClickable(true);
            frame.addView(loading, -1, -1);
        }
        if (system) {
            android.widget.Button exit = new android.widget.Button(this);
            exit.setText("退出容器");
            exit.setOnClickListener(v -> finish());
            frame.addView(exit, new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.END));
        }
        session.bind(this);
        view.getHolder().addCallback(this);
        setContentView(frame);
    }

    @Override public Object onRetainNonConfigurationInstance() { return session; }
    @Override protected void onPause() {
        if (session != null) session.suspendIme(this);
        super.onPause();
    }

    @Override protected void onDestroy() {
        if (session != null) session.unbind(this, isChangingConfigurations());
        super.onDestroy();
    }

    @Override public void surfaceCreated(SurfaceHolder holder) {}

    @Override public void surfaceChanged(SurfaceHolder holder, int format, int w, int h) {
        if (isFinishing() || isDestroyed() || !holder.getSurface().isValid()) return;
        generation = session.attach(this, view);
    }

    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        session.detach(this, generation);
    }

    void ready() {
        if (loading != null) loading.setVisibility(View.GONE);
    }

    void ended(boolean success, boolean firstFrame) {
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (!activity) return;
        if (success) finish();
        else {
            loading.setText(firstFrame ? "应用运行中断\n请返回后重新打开" : "应用启动失败\n请返回并检查所选 APK");
            loading.setVisibility(View.VISIBLE);
        }
    }
}
