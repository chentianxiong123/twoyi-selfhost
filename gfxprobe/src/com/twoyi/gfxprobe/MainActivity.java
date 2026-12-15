package com.twoyi.gfxprobe;

import android.app.Activity;
import android.os.Bundle;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

public class MainActivity extends Activity {
    static { System.loadLibrary("gfxprobe"); }
    private native String runProbe();
    private TextView tv;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        tv = new TextView(this);
        tv.setTextSize(10f);
        tv.setTextIsSelectable(true);
        tv.setPadding(16, 16, 16, 16);
        tv.setText("running gfx probe...");
        setContentView(new ScrollView(this) {{ addView(tv); }});
        new Thread(new Runnable() {
            @Override
            public void run() {
                final String report = runProbe();
                try {
                    File f = new File(getFilesDir(), "gfx_report.txt");
                    FileOutputStream out = new FileOutputStream(f);
                    out.write(report.getBytes(StandardCharsets.UTF_8));
                    out.close();
                } catch (Exception e) {
                    android.util.Log.e("GFXPROBE", "write failed", e);
                }
                runOnUiThread(new Runnable() {
                    @Override public void run() { tv.setText(report); }
                });
            }
        }).start();
    }
}
