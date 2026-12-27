package io.androidcontainer.calculator;
import android.app.Activity; import android.os.Bundle; import android.graphics.Color; import android.widget.*;
public final class SecondActivity extends Activity {
 public void onCreate(Bundle b){ super.onCreate(b); LinearLayout l=new LinearLayout(this); l.setOrientation(LinearLayout.VERTICAL); l.setPadding(32,64,32,32); l.setBackgroundColor(Color.rgb(16,36,43)); TextView t=new TextView(this); t.setText("第二页面\nActivity B"); t.setTextColor(Color.WHITE); t.setTextSize(28); l.addView(t); setContentView(l); }
}
