// SPDX-License-Identifier: GPL-3.0-or-later
package org.pokopia.synthetic;

import android.app.Activity;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.util.Log;
import android.widget.TextView;
import android.widget.ScrollView;
import android.view.ViewGroup;
import android.view.WindowInsets;

public final class MainActivity extends Activity {
    static {
        System.loadLibrary("pokopia_lifted");
    }

    private static native String runProof();

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        if (getActionBar() != null) getActionBar().hide();
        TextView output = new TextView(this);
        output.setTextColor(Color.BLACK);
        output.setBackgroundColor(Color.WHITE);
        output.setTextSize(18);
        if (Build.VERSION.SDK_INT >= 29) output.setForceDarkAllowed(false);
        output.setPadding(24, 48, 24, 24);
        output.setText("Running synthetic NSO bootstrap on an app-owned background thread...");
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(Color.WHITE);
        if (Build.VERSION.SDK_INT >= 29) scroll.setForceDarkAllowed(false);
        scroll.setOnApplyWindowInsetsListener((view, insets) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets bars = insets.getInsets(
                    WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                view.setPadding(bars.left, bars.top, bars.right, bars.bottom);
            } else {
                view.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(),
                    insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
            }
            return insets;
        });
        scroll.addView(output, new ScrollView.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        setContentView(scroll, new ViewGroup.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        scroll.requestApplyInsets();
        new Thread(() -> {
            Log.i("PokopiaSynthetic", "Starting native proof off the UI thread");
            String report = runProof();
            if (report.startsWith("PASS:")) {
                Log.i("PokopiaSynthetic", report);
            } else {
                Log.e("PokopiaSynthetic", report);
            }
            runOnUiThread(() -> {
                if (!isDestroyed()) output.setText(report);
            });
        }, "PokopiaGuestMain").start();
    }
}
