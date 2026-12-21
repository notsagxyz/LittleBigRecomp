// Drivers de GPU propios (p. ej. PanVK o Turnip): el usuario elige un .zip con el mismo formato que usan
// los emuladores (meta.json + la .so del driver) y se copia a files/drivers/<id>/. El runtime lo carga
// con libadrenotools en lugar del driver del sistema (vk_backend.cpp).
package io.github.lbpport;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.util.Log;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import org.json.JSONObject;

final class Drivers {
    static final int REQ_PICK = 0x1BD;
    private static Activity activity;
    // Resultado de la última instalación para el menú: "ok:<id>", "err:<mensaje>", "busy" o "".
    static volatile String result = "";

    private Drivers() {}

    static void init(Activity a) { activity = a; }

    static void pick() {
        final Activity a = activity;
        if (a == null) return;
        a.runOnUiThread(new Runnable() { @Override public void run() {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            i.addCategory(Intent.CATEGORY_OPENABLE);
            i.setType("*/*");
            i.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {"application/zip", "application/x-zip-compressed", "application/octet-stream"});
            try {
                a.startActivityForResult(i, REQ_PICK);
            } catch (Exception e) {
                result = "err:No file picker available";
            }
        }});
    }

    static void onPicked(final Uri uri) {
        if (uri == null) return;
        result = "busy";
        new Thread(new Runnable() { @Override public void run() {
            try {
                result = "ok:" + install(uri);
            } catch (Exception e) {
                Log.e("LBP", "driver: no se pudo instalar: " + e);
                String m = e.getMessage();
                result = "err:" + (m != null ? m : "Could not install the driver");
            }
        }}, "driver-install").start();
    }

    private static String install(Uri uri) throws Exception {
        File root = new File(activity.getFilesDir(), "drivers");
        File tmp = new File(root, ".incoming");
        delete(tmp);
        if (!tmp.mkdirs()) throw new Exception("Could not write the driver");
        String soName = null;
        int soCount = 0;
        try (InputStream in = activity.getContentResolver().openInputStream(uri);
             ZipInputStream zip = new ZipInputStream(in)) {
            ZipEntry e;
            byte[] buf = new byte[1 << 16];
            while ((e = zip.getNextEntry()) != null) {
                if (e.isDirectory()) continue;
                String name = new File(e.getName()).getName();   // sin carpetas: nada fuera de tmp
                if (!name.equals("meta.json") && !name.endsWith(".so")) continue;
                try (OutputStream out = new FileOutputStream(new File(tmp, name))) {
                    int n;
                    while ((n = zip.read(buf)) > 0) out.write(buf, 0, n);
                }
                if (name.endsWith(".so")) { soName = name; soCount++; }
            }
        } catch (java.util.zip.ZipException ze) {
            throw new Exception("That file is not a .zip driver package");
        }
        String name, lib;
        File meta = new File(tmp, "meta.json");
        if (meta.exists()) {
            JSONObject j = new JSONObject(read(meta));
            lib = j.optString("libraryName", "");
            name = j.optString("name", "");
            String ver = j.optString("driverVersion", "");
            if (name.isEmpty()) name = lib;
            if (!ver.isEmpty() && !name.contains(ver)) name = name + " " + ver;
        } else if (soCount == 1) {
            lib = soName;
            name = soName;
        } else {
            throw new Exception("No driver found in that .zip (needs meta.json and a .so)");
        }
        File so = new File(tmp, lib);
        if (lib.isEmpty() || !so.exists() || !isElf(so)) throw new Exception("The driver library is missing from the .zip");
        // meta.json propio, simple, para el runtime: nombre a mostrar y la biblioteca a cargar
        JSONObject out = new JSONObject();
        out.put("name", name);
        out.put("libraryName", lib);
        write(meta, out.toString());
        String id = name.replaceAll("[^A-Za-z0-9._-]+", "_");
        if (id.isEmpty() || id.startsWith(".")) id = "driver" + id;
        File dest = new File(root, id);
        delete(dest);
        if (!tmp.renameTo(dest)) throw new Exception("Could not write the driver");
        Log.i("LBP", "driver instalado: " + name + " (" + lib + ")");
        return id;
    }

    private static boolean isElf(File f) throws Exception {
        try (InputStream in = new FileInputStream(f)) {
            byte[] h = new byte[4];
            return in.read(h) == 4 && h[0] == 0x7F && h[1] == 'E' && h[2] == 'L' && h[3] == 'F';
        }
    }

    private static String read(File f) throws Exception {
        try (InputStream in = new FileInputStream(f)) {
            byte[] b = new byte[(int) Math.min(f.length(), 1 << 20)];
            int n = 0, r;
            while (n < b.length && (r = in.read(b, n, b.length - n)) > 0) n += r;
            return new String(b, 0, n, StandardCharsets.UTF_8);
        }
    }

    private static void write(File f, String s) throws Exception {
        try (OutputStream o = new FileOutputStream(f)) { o.write(s.getBytes(StandardCharsets.UTF_8)); }
    }

    static void delete(File f) {
        File[] kids = f.listFiles();
        if (kids != null) for (File k : kids) delete(k);
        f.delete();
    }

    // Reinicia la app (el driver de Vulkan solo se puede cambiar al arrancar): un proceso aparte
    // (RestartActivity) cierra este y vuelve a abrir la app.
    static void restart() {
        Activity a = activity;
        if (a == null) return;
        Intent i = new Intent(a, RestartActivity.class);
        i.putExtra(RestartActivity.EXTRA_PID, android.os.Process.myPid());
        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        a.startActivity(i);
    }
}
