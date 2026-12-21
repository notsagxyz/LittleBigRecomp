// El juego: SDLActivity carga libSDL3.so y libmain.so (runtime + código recompilado) y llama a
// SDL_main con estos argumentos. El ISO se abre acá (permiso del selector de documentos) y el
// runtime lo lee por el descriptor: "--iso fd:N".
package io.github.lbpport;

import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.util.Log;
import java.io.File;
import java.io.IOException;
import org.libsdl.app.SDLActivity;

public class GameActivity extends SDLActivity {
    @Override
    protected void onCreate(Bundle state) {
        Updater.init(this);
        Drivers.init(this);
        super.onCreate(state);
    }

    // Para el menú (launcher.cpp, por JNI): buscar y aplicar actualizaciones.
    public static void updateCheck(String current) { Updater.check(current); }
    public static void updateStart() { Updater.start(); }
    public static int updateState() { return Updater.state; }
    public static int updateProgress() { return Updater.progress; }
    public static String updateTag() { return Updater.latestTag; }
    public static String updateMessage() { return Updater.message; }
    // Drivers de GPU propios
    public static void driverPick() { Drivers.pick(); }
    public static String driverPoll() { String r = Drivers.result; if (!r.equals("busy")) Drivers.result = ""; return r; }
    public static void restartApp() { Drivers.restart(); }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == Drivers.REQ_PICK) {
            if (resultCode == RESULT_OK && data != null) Drivers.onPicked(data.getData());
            return;
        }
        super.onActivityResult(requestCode, resultCode, data);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "main"};
    }

    @Override
    protected String[] getArguments() {
        Uri iso = IsoPickerActivity.savedIso(this);
        if (iso != null) {
            try {
                ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(iso, "r");
                if (pfd != null) {
                    // --libdir: donde Android instaló el compilador (libllvm.so); --datadir: el juego compilado queda ahí
                    return new String[] {"--iso", "fd:" + pfd.detachFd(),
                        "--libdir", getApplicationInfo().nativeLibraryDir, "--datadir", getFilesDir().getAbsolutePath()};
                }
            } catch (Exception e) {
                Log.e("LBP", "no se pudo abrir el ISO: " + e);
            }
        }
        // Sin ISO usable: que el selector lo vuelva a pedir en el próximo arranque.
        try {
            new File(getFilesDir(), "reset_iso").createNewFile();
        } catch (IOException ignored) {
        }
        return new String[] {"--iso", "fd:-1"};
    }
}
