package io.androidcontainer.calculator;

import android.app.Activity;
import android.os.Bundle;
import android.widget.*;
import java.math.BigDecimal;
import java.math.MathContext;

public final class CalculatorActivity extends Activity {
    private TextView result, expression;
    private String op = "";
    private BigDecimal left;
    private boolean replace = true;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        setContentView(R.layout.calculator);
        result = findViewById(R.id.result);
        expression = findViewById(R.id.expression);
        android.content.SharedPreferences history = getSharedPreferences("history", MODE_PRIVATE);
        result.setText(history.getString("result", "0"));
        expression.setText(history.getString("expression", ""));
        LinearLayout layout = (LinearLayout) result.getParent();
        Button next = new Button(this); next.setText("打开第二页面"); next.setOnClickListener(v -> startActivity(new android.content.Intent(this, SecondActivity.class))); layout.addView(next, 0, new LinearLayout.LayoutParams(-1, 64));
        for (String keys : new String[]{"C±⌫÷", "789×", "456−", "123+", "0.="}) {
            LinearLayout row = new LinearLayout(this);
            layout.addView(row, new LinearLayout.LayoutParams(-1, 0, 1));
            for (String key : keys.split("")) {
                if (key.isEmpty()) continue;
                Button button = new Button(this);
                button.setText(key.equals("⌫") ? "退" : key);
                button.setTextSize(24);
                button.setTextColor(0xff10242b);
                int color = "÷×−+=".contains(key) ? 0xff82dec0 : "C±⌫".contains(key) ? 0xfff6c69c : 0xffe5eeee;
                button.setBackgroundTintList(android.content.res.ColorStateList.valueOf(color));
                button.setOnClickListener(v -> press(key));
                row.addView(button, new LinearLayout.LayoutParams(0, -1, key.equals("0") ? 2 : 1));
            }
        }
    }

    private void press(String key) {
        update(key);
        if (key.equals("=") || key.equals("C")) {
            getSharedPreferences("history", MODE_PRIVATE).edit()
                    .putString("result", result.getText().toString())
                    .putString("expression", expression.getText().toString()).apply();
        }
    }

    private void update(String key) {
        String value = result.getText().toString();
        if (key.equals("C") || value.equals("Error")) {
            op = ""; replace = true; result.setText("0"); expression.setText("");
        } else if (key.equals("⌫")) {
            if (!replace) result.setText(value.length() <= 1 || value.matches("-.") ? "0" : value.substring(0, value.length()-1));
        } else if (key.equals("±")) {
            result.setText(value.startsWith("-") ? value.substring(1) : "-" + value);
        } else if ("÷×−+=".contains(key)) {
            BigDecimal right = new BigDecimal(value);
            if (!op.isEmpty() && !replace) {
                expression.setText(left.toPlainString() + " " + op + " " + value + " =");
                try {
                    switch (op) {
                        case "+": right = left.add(right); break;
                        case "−": right = left.subtract(right); break;
                        case "×": right = left.multiply(right); break;
                        case "÷": right = left.divide(right, MathContext.DECIMAL64); break;
                    }
                } catch (ArithmeticException error) { result.setText("Error"); return; }
                result.setText(right.stripTrailingZeros().toPlainString());
            }
            left = right; replace = true;
            op = key.equals("=") ? "" : key;
            if (!op.isEmpty()) expression.setText(result.getText() + " " + op);
        } else {
            if (replace) { value = "0"; if (op.isEmpty()) expression.setText(""); }
            replace = false;
            if (key.equals(".") && value.contains(".")) return;
            if (value.length() < 12) result.setText(value.equals("0") && !key.equals(".") ? key : value + key);
        }
    }
}
