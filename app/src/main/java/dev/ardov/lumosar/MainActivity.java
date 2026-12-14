package dev.ardov.lumosar;

import android.app.Activity;
import android.graphics.*;
import android.os.Bundle;
import android.view.WindowManager;
import android.util.Log;

public final class MainActivity extends Activity {
    static {
        System.loadLibrary("openxr_loader");
        System.loadLibrary("lumos_ar");
    }
    private native void runXR();
    private Home home;
    private volatile boolean closing;
    private final Bitmap panel = Bitmap.createBitmap(512, 112, Bitmap.Config.ARGB_8888);

    @Override
    public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        home = new Home(new DemoLights());
        new Thread(this::runXR, "LumosAR-XR").start();
    }
    @Override
    public void onResume() {
        super.onResume();
        home.active = true;
    }
    @Override
    public void onPause() {
        home.active = false;
        super.onPause();
    }
    @Override
    public void onDestroy() {
        closing = true;
        home.close();
        super.onDestroy();
    }
    void ended(String error) {
        runOnUiThread(() -> {
            if (!error.isEmpty())
                Log.e("Lumos AR", error);
            finish();
        });
    }
    int count() { return home.lamps == null ? 0 : home.lamps.length; }
    int pullSignal(int i) { return home.pullSignal(i); }
    int state(int i) { return home.state(i); }
    String name(int i) { return home.lamps[i].light.name(); }
    int notice() { return home.notice(); }
    boolean primaryRight(boolean defaultRight) {
        return getSharedPreferences("controls", MODE_PRIVATE).getBoolean("primaryRight", defaultRight);
    }
    void savePrimaryRight(boolean right) {
        getSharedPreferences("controls", MODE_PRIVATE).edit().putBoolean("primaryRight", right).apply();
    }
    boolean hidden(int i) {
        return getPreferences(0).getBoolean("hidden." + home.lamps[i].light.id(), false);
    }
    void setHidden(int i, boolean hidden) {
        getPreferences(0).edit().putBoolean("hidden." + home.lamps[i].light.id(), hidden).apply();
    }
    String anchor(int i) { return getPreferences(0).getString(home.lamps[i].light.id(), ""); }
    boolean save(int i, String uuid) {
        return getPreferences(0).edit().putString(home.lamps[i].light.id(), uuid).commit();
    }
    boolean colorable(int i) {
        return home.lamps[i].light.colorable();
    }
    void change(int[] indices, int rgb) { home.change(indices, rgb); }

    Bitmap label(String text, boolean accent) {
        panel.eraseColor(0);
        Canvas canvas = new Canvas(panel);
        Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        paint.setColor(accent ? 0xff95ffe1 : 0xe50e1624);
        canvas.drawRoundRect(3, 3, 509, 109, 53, 53, paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(3);
        paint.setColor(accent ? 0xffd5fff5 : 0x6593dedb);
        canvas.drawRoundRect(4, 4, 508, 108, 52, 52, paint);
        paint.setStyle(Paint.Style.FILL);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(51);
        paint.setTypeface(Typeface.create("sans-serif-medium", 0));
        float width = paint.measureText(text);
        if (width > 446)
            paint.setTextSize(51 * 446 / width);
        paint.setColor(accent ? 0xff06271e : 0xfff1fffe);
        canvas.drawText(text, 256, 56 - (paint.ascent() + paint.descent()) * .5f, paint);
        return panel;
    }
}
