// Primer arranque: le pide al usuario su propio ISO de LittleBigPlanet (PSP) con el selector de
// documentos del sistema y guarda el permiso de lectura. En los arranques siguientes pasa directo
// al juego. Si el runtime dejó la marca "reset_iso" (el ISO no sirvió), lo vuelve a pedir.
package io.github.lbpport;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.io.File;

public class IsoPickerActivity extends Activity {
    static final String PREFS = "lbp";
    static final String KEY_ISO = "iso_uri";
    private static final int REQ_PICK = 1;

    private TextView mStatus;

    static Uri savedIso(Activity a) {
        String s = a.getSharedPreferences(PREFS, MODE_PRIVATE).getString(KEY_ISO, null);
        return s == null ? null : Uri.parse(s);
    }

    static boolean canOpen(Activity a, Uri uri) {
        try (ParcelFileDescriptor pfd = a.getContentResolver().openFileDescriptor(uri, "r")) {
            return pfd != null;
        } catch (Exception e) {
            return false;
        }
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        SharedPreferences prefs = getSharedPreferences(PREFS, MODE_PRIVATE);
        File reset = new File(getFilesDir(), "reset_iso");
        boolean wasRejected = reset.exists();
        if (wasRejected) {
            reset.delete();
            prefs.edit().remove(KEY_ISO).apply();
        }
        Uri iso = savedIso(this);
        if (iso != null && canOpen(this, iso)) {
            startGame();
            return;
        }
        buildUi(wasRejected ? "That file didn't work. Please choose the LittleBigPlanet ISO (USA)."
                            : iso != null ? "The saved ISO can't be opened anymore. Please choose it again." : null);
    }

    private int dp(float v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private void buildUi(String warning) {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setGravity(Gravity.CENTER);
        root.setPadding(dp(32), dp(24), dp(32), dp(24));
        GradientDrawable bg = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] {Color.rgb(14, 18, 36), Color.rgb(32, 48, 80)});
        root.setBackground(bg);

        TextView title = new TextView(this);
        title.setText("LittleBigPlanet");
        title.setTextColor(Color.WHITE);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 34);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        root.addView(title);

        TextView sub = new TextView(this);
        sub.setText("N A T I V E   P O R T");
        sub.setTextColor(Color.rgb(255, 190, 60));
        sub.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        sub.setGravity(Gravity.CENTER);
        sub.setPadding(0, dp(2), 0, dp(20));
        root.addView(sub);

        TextView body = new TextView(this);
        body.setText("To play, choose your own LittleBigPlanet PSP ISO (USA, UCUS-98744).\n"
                + "The game files stay on your device and are never copied or uploaded.");
        body.setTextColor(Color.rgb(200, 208, 225));
        body.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        body.setGravity(Gravity.CENTER);
        body.setLineSpacing(0, 1.2f);
        root.addView(body);

        mStatus = new TextView(this);
        mStatus.setTextColor(Color.rgb(255, 140, 120));
        mStatus.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        mStatus.setGravity(Gravity.CENTER);
        mStatus.setPadding(0, dp(12), 0, 0);
        mStatus.setText(warning == null ? "" : warning);
        mStatus.setVisibility(warning == null ? View.GONE : View.VISIBLE);
        root.addView(mStatus);

        Button pick = new Button(this);
        pick.setText("CHOOSE ISO");
        pick.setAllCaps(false);
        pick.setTextColor(Color.rgb(50, 30, 0));
        pick.setTextSize(TypedValue.COMPLEX_UNIT_SP, 17);
        pick.setTypeface(Typeface.DEFAULT_BOLD);
        GradientDrawable pill = new GradientDrawable();
        pill.setColor(Color.rgb(255, 190, 60));
        pill.setCornerRadius(dp(28));
        pick.setBackground(pill);
        pick.setPadding(dp(36), dp(12), dp(36), dp(12));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, dp(56));
        lp.topMargin = dp(28);
        root.addView(pick, lp);
        pick.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) { openPicker(); }
        });

        setContentView(root);
        hideSystemBars(root);
    }

    private void hideSystemBars(View v) {
        if (android.os.Build.VERSION.SDK_INT >= 30) {
            v.post(new Runnable() {
                @Override public void run() {
                WindowInsetsController c = getWindow().getInsetsController();
                if (c != null) {
                    c.hide(WindowInsets.Type.systemBars());
                    c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                }
                }
            });
        }
    }

    private void openPicker() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");   // los .iso no tienen un tipo MIME fijo en Android
        i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(i, REQ_PICK);
    }

    @Override
    protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (req != REQ_PICK || res != RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        try {
            getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException ignored) {
            // algunos proveedores no dan permiso persistente: sirve igual para esta sesión
        }
        if (!canOpen(this, uri)) {
            mStatus.setText("That file can't be opened. Choose an ISO stored on this device.");
            mStatus.setVisibility(View.VISIBLE);
            return;
        }
        getSharedPreferences(PREFS, MODE_PRIVATE).edit().putString(KEY_ISO, uri.toString()).apply();
        startGame();
    }

    private void startGame() {
        Intent g = new Intent(this, GameActivity.class);
        if (getIntent().getBooleanExtra("bink60", false)) g.putExtra("bink60", true);
        startActivity(g);
        finish();
    }
}
