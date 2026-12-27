package io.androidcontainer.calculator;

import android.app.Activity;
import android.os.Bundle;
import android.widget.TextView;

public final class SecondActivity extends Activity {
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        TextView title = new TextView(this);
        title.setPadding(32,64,32,32);
        title.setBackgroundColor(0xff10242b);
        title.setText("第二页面\nActivity B");
        title.setTextColor(0xffffffff);
        title.setTextSize(28);
        setContentView(title);
    }
}
