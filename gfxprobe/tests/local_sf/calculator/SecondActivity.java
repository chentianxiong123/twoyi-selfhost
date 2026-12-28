package io.androidcontainer.calculator;

import android.app.Activity;
import android.app.Dialog;
import android.os.Bundle;
import android.view.Gravity;
import android.view.WindowManager.LayoutParams;
import android.widget.TextView;

public final class SecondActivity extends Activity {
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        TextView title = new TextView(this);
        title.setPadding(32,64,32,32);
        title.setBackgroundColor(0xff10242b);
        title.setText("第二页面\nActivity B\n\n点击打开全屏窗口");
        title.setTextColor(0xffffffff);
        title.setTextSize(28);
        title.setOnClickListener(v -> showPage(1));
        setContentView(title);
    }

    private void showPage(int depth) {
        Dialog dialog = new Dialog(this, android.R.style.Theme_Material_NoActionBar_Fullscreen);
        TextView page = new TextView(dialog.getContext());
        page.setGravity(Gravity.CENTER);
        page.setTextSize(24);
        page.setTextColor(0xffffffff);
        page.setBackgroundColor(0xff18385d);
        page.setText("全屏窗口 " + depth + "\n点击切换颜色");
        page.setOnClickListener(v -> {
            page.setOnLongClickListener(null);
            page.setBackgroundColor(0xff146056);
            page.setText("全屏窗口 " + depth + "\n点击再开一层，返回关闭");
            page.setOnClickListener(next -> showPage(depth + 1));
        });
        // A delayed update lets the display disconnect while the guest stays live.
        page.setOnLongClickListener(v -> {
            v.postDelayed(() -> {
                if (dialog.isShowing()) page.performClick();
            }, 2500);
            return true;
        });
        dialog.setContentView(page);
        dialog.getWindow().clearFlags(LayoutParams.FLAG_DIM_BEHIND);
        dialog.getWindow().setLayout(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT);
        dialog.show();
    }
}
