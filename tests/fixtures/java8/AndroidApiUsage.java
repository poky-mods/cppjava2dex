package com.cj2d.fixtures.j8;

import android.os.Bundle;
import android.util.Log;

public class AndroidApiUsage {
    private static final String TAG = "AndroidApiUsage";

    public static Bundle makeBundle(String message) {
        Bundle bundle = new Bundle();
        bundle.putString("message", message);
        bundle.putInt("length", message.length());
        return bundle;
    }

    public static int logSummary(String message) {
        Bundle bundle = makeBundle(message);
        int length = bundle.getInt("length", -1);
        Log.d(TAG, "message=" + bundle.getString("message") + " length=" + length);
        return length;
    }
}
