// SPDX-License-Identifier: GPL-3.0-or-later
package org.pokopia.synthetic;

import android.app.Activity;
import android.os.Bundle;
import android.util.Log;
import android.widget.TextView;

public final class MainActivity extends Activity {
    static {
        System.loadLibrary("pokopia_lifted");
    }

    private static native String runProof();

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        String report = runProof();
        if (report.startsWith("PASS:")) {
            Log.i("PokopiaSynthetic", report);
        } else {
            Log.e("PokopiaSynthetic", report);
        }
        TextView output = new TextView(this);
        output.setPadding(24, 48, 24, 24);
        output.setText(report);
        setContentView(output);
    }
}
