package io.androidcontainer.home;

import android.app.Activity;
import android.content.pm.PackageInfo;
import android.os.SystemClock;
import android.os.UserManager;
import android.util.Log;
import android.view.ViewGroup;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.LinearLayout;

/** Opt-in real guest WebView check, attached to HOME in the offscreen session. */
final class WebViewCheck extends WebViewClient {
    private static boolean started;
    private static long readyAt;
    private final LinearLayout parent;
    private final WebView web;
    private int stage;
    private boolean evaluating;
    private boolean done;

    private WebViewCheck(Activity activity, LinearLayout parent) {
        this.parent = parent;
        web = new WebView(activity);
        PackageInfo provider = WebView.getCurrentWebViewPackage();
        if (provider == null || !"com.android.webview".equals(provider.packageName))
            throw new IllegalStateException("Unexpected guest WebView provider");
        Log.i("ContainerHome", "webview provider=" + provider.packageName +
                " version=" + provider.versionName);
        web.getSettings().setJavaScriptEnabled(true);
        web.setWebViewClient(this);
        parent.addView(web, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 240));
        web.postDelayed(() -> fail("deadline stage=" + stage), 40000);
        web.loadDataWithBaseURL("https://container.invalid/check",
                "<!doctype html><title>container-local</title><p id='value'>中文</p>",
                "text/html", null, "https://container.invalid/check");
    }

    static void start(Activity activity, LinearLayout parent) {
        start(activity, parent, SystemClock.elapsedRealtime() + 30000);
    }

    private static void start(Activity activity, LinearLayout parent, long deadline) {
        if (started || activity.isDestroyed()) return;
        // HOME is direct-boot aware; Chromium's preferences need real CE
        // storage. Never initialize its singleton in the locked user phase.
        if (!activity.getSystemService(UserManager.class).isUserUnlocked() || !BootReceiver.bootCompleted ||
                (readyAt == 0 || SystemClock.elapsedRealtime() < readyAt)) {
            if (activity.getSystemService(UserManager.class).isUserUnlocked() && BootReceiver.bootCompleted && readyAt == 0)
                readyAt = SystemClock.elapsedRealtime() + 8000;
            if (SystemClock.elapsedRealtime() >= deadline) {
                started = true;
                Log.e("ContainerHome", "webview check failed: boot/unlock deadline");
            } else parent.postDelayed(() -> start(activity, parent, deadline), 100);
            return;
        }
        started = true;
        try {
            Log.i("ContainerHome", "webview fixture=unlocked-guest-window keep-screen-on=1");
            new WebViewCheck(activity, parent);
        } catch (Exception error) {
            Log.e("ContainerHome", "webview check failed: startup", error);
        }
    }

    @Override public void onPageFinished(WebView view, String url) {
        if (done || evaluating) return;
        if ((stage == 0 && !"https://container.invalid/check".equals(url)) ||
                (stage == 1 && !"https://example.org/".equals(url))) return;
        evaluating = true;
        String expression = stage == 0 ?
                "document.title === 'container-local' && document.getElementById('value').textContent === '中文' && 6*7 === 42" :
                "document.title === 'Example Domain' && document.body.innerText.includes('documentation examples') && !!document.querySelector('a[href*=iana]')";
        web.evaluateJavascript(expression, result -> {
            evaluating = false;
            if (done) return;
            if (!"true".equals(result)) {
                web.evaluateJavascript("JSON.stringify([location.href, document.readyState, document.title, document.body ? document.body.innerText.substring(0,240) : null, Array.from(document.links, a => a.href).slice(0,3)])",
                        detail -> fail("DOM stage=" + stage + " result=" + result + " page=" + detail));
                return;
            }
            if (stage++ == 0) {
                Log.i("ContainerHome", "webview local-dom passed");
                web.loadUrl("https://example.org/");
            } else {
                Log.i("ContainerHome", "webview local-dom=1 https-dom=1 provider=com.android.webview passed");
                finish();
            }
        });
    }

    @Override public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
        if (request.isForMainFrame()) fail("main-frame code=" + error.getErrorCode() +
                " detail=" + error.getDescription());
    }

    private void fail(String message) {
        if (done) return;
        Log.e("ContainerHome", "webview check failed: " + message);
        finish();
    }

    private void finish() {
        done = true;
        // Leave the callback before stopping and destroying its WebView.
        web.post(() -> {
            parent.removeView(web);
            web.stopLoading();
            web.destroy();
        });
    }
}
