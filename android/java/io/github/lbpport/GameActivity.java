// El juego: SDLActivity carga libSDL3.so y libmain.so (runtime + código recompilado) y llama a
// SDL_main con estos argumentos. El ISO se abre acá (permiso del selector de documentos) y el
// runtime lo lee por el descriptor: "--iso fd:N".
package io.github.lbpport;

import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.util.Log;
import java.io.File;
import java.io.IOException;
import org.libsdl.app.SDLActivity;

public class GameActivity extends SDLActivity {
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
                    // Prueba (solo por adb: am start ... --ez bink60 true): videos Bink a 60 fps
                    if (getIntent().getBooleanExtra("bink60", false))
                        return new String[] {"--iso", "fd:" + pfd.detachFd(), "--bink60"};
                    return new String[] {"--iso", "fd:" + pfd.detachFd()};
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
