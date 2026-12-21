// Corre en su propio proceso (":restart" en el manifiesto): cierra el proceso del juego y vuelve a
// abrir la app desde el principio. Sirve para aplicar un cambio de driver de GPU.
package io.github.lbpport;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;

public class RestartActivity extends Activity {
    static final String EXTRA_PID = "pid";

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        int pid = getIntent().getIntExtra(EXTRA_PID, -1);
        if (pid > 0) android.os.Process.killProcess(pid);
        Intent i = getPackageManager().getLaunchIntentForPackage(getPackageName());
        if (i != null) {
            i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
            startActivity(i);
        }
        finish();
        Runtime.getRuntime().exit(0);
    }
}
