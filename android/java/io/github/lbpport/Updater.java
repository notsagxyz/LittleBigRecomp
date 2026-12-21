// Actualización desde el menú: busca el último release en GitHub y, si es más nuevo, baja el APK y se
// lo pasa al instalador del sistema (PackageInstaller). Android solo lo acepta si está firmado con la
// misma clave, y al actualizar conserva los datos de la app: partidas guardadas, ajustes, el juego ya
// preparado y el permiso sobre el ISO.
package io.github.lbpport;

import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageInstaller;
import android.os.Build;
import android.util.Log;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import org.json.JSONArray;
import org.json.JSONObject;

public final class Updater {
    static final String LATEST = "https://api.github.com/repos/notsagxyz/LittleBigRecomp/releases/latest";
    static final String ACTION = "io.github.lbpport.UPDATE_STATUS";

    // Estados que lee el menú (launcher.cpp)
    public static final int CHECKING = 0, UP_TO_DATE = 1, AVAILABLE = 2, DOWNLOADING = 3, INSTALLING = 4, FAILED = 5;

    static volatile int state = CHECKING;
    static volatile int progress = 0;        // 0-100 mientras baja
    static volatile String latestTag = "";
    static volatile String message = "";
    static String apkUrl;
    static long apkSize;
    static Context ctx;
    static boolean receiverOn;

    static void init(Context c) { ctx = c.getApplicationContext(); }

    // "v0.1.10" > "0.1.9": compara número por número
    static boolean newer(String tag, String current) {
        String[] a = tag.replaceAll("^[vV]", "").split("\\."), b = current.split("\\.");
        for (int i = 0; i < Math.max(a.length, b.length); i++) {
            int x = i < a.length ? num(a[i]) : 0, y = i < b.length ? num(b[i]) : 0;
            if (x != y) return x > y;
        }
        return false;
    }

    static int num(String s) {
        try { return Integer.parseInt(s.replaceAll("[^0-9].*$", "")); } catch (Exception e) { return 0; }
    }

    static HttpURLConnection open(String url) throws Exception {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        c.setRequestProperty("User-Agent", "LittleBigRecomp");
        c.setConnectTimeout(10000);
        c.setReadTimeout(20000);
        c.setInstanceFollowRedirects(true);   // los archivos del release redirigen a otro servidor de GitHub
        return c;
    }

    public static void check(final String current) {
        state = CHECKING;
        new Thread(new Runnable() { public void run() {
            try {
                HttpURLConnection c = open(LATEST);
                c.setRequestProperty("Accept", "application/vnd.github+json");
                if (c.getResponseCode() != 200) throw new Exception("HTTP " + c.getResponseCode());
                InputStream in = c.getInputStream();
                ByteArrayOutputStream buf = new ByteArrayOutputStream();
                byte[] b = new byte[16384];
                for (int n; (n = in.read(b)) > 0; ) buf.write(b, 0, n);
                in.close();
                JSONObject rel = new JSONObject(buf.toString("UTF-8"));
                String tag = rel.getString("tag_name");
                JSONArray assets = rel.getJSONArray("assets");
                String url = null; long size = 0;
                for (int i = 0; i < assets.length(); i++) {
                    JSONObject a = assets.getJSONObject(i);
                    if (a.getString("name").endsWith(".apk")) { url = a.getString("browser_download_url"); size = a.getLong("size"); break; }
                }
                latestTag = tag;
                if (url != null && newer(tag, current)) { apkUrl = url; apkSize = size; state = AVAILABLE; }
                else state = UP_TO_DATE;
                Log.i("LBP", "actualización: última " + tag + ", instalada " + current + (state == AVAILABLE ? " -> hay una nueva" : ""));
            } catch (Exception e) {
                Log.w("LBP", "actualización: no se pudo consultar GitHub: " + e);
                state = UP_TO_DATE;   // sin internet o GitHub caído: el menú no muestra nada
            }
        }}).start();
    }

    public static void start() {
        if (state != AVAILABLE && state != FAILED) return;
        state = DOWNLOADING;
        progress = 0;
        new Thread(new Runnable() { public void run() {
            PackageInstaller.Session s = null;
            try {
                listen();
                PackageInstaller pi = ctx.getPackageManager().getPackageInstaller();
                PackageInstaller.SessionParams p = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
                p.setAppPackageName(ctx.getPackageName());
                if (apkSize > 0) p.setSize(apkSize);
                int id = pi.createSession(p);
                s = pi.openSession(id);
                HttpURLConnection c = open(apkUrl);
                if (c.getResponseCode() != 200) throw new Exception("HTTP " + c.getResponseCode());
                long total = apkSize > 0 ? apkSize : c.getContentLength();
                InputStream in = c.getInputStream();
                OutputStream out = s.openWrite("base.apk", 0, total > 0 ? total : -1);
                byte[] b = new byte[65536];
                long done = 0;
                for (int n; (n = in.read(b)) > 0; ) {
                    out.write(b, 0, n);
                    done += n;
                    if (total > 0) progress = (int) (done * 100 / total);
                }
                in.close();
                s.fsync(out);
                out.close();
                Intent i = new Intent(ACTION).setPackage(ctx.getPackageName());
                int fl = PendingIntent.FLAG_UPDATE_CURRENT | (Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0);
                PendingIntent pend = PendingIntent.getBroadcast(ctx, id, i, fl);
                state = INSTALLING;
                s.commit(pend.getIntentSender());
                s.close();
                Log.i("LBP", "actualización: " + latestTag + " bajada, esperando al instalador");
            } catch (Exception e) {
                if (s != null) s.abandon();
                fail("download failed (" + e.getMessage() + ")");
            }
        }}).start();
    }

    static void fail(String why) {
        message = why;
        state = FAILED;
        Log.e("LBP", "actualización: " + why);
    }

    // El instalador avisa acá: pedir confirmación al usuario, o cómo terminó.
    static synchronized void listen() {
        if (receiverOn) return;
        receiverOn = true;
        BroadcastReceiver r = new BroadcastReceiver() {
            @Override public void onReceive(Context c, Intent in) {
                int st = in.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
                if (st == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                    Intent confirm = (Intent) in.getParcelableExtra(Intent.EXTRA_INTENT);
                    if (confirm != null) { confirm.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK); c.startActivity(confirm); }
                } else if (st == PackageInstaller.STATUS_SUCCESS) {
                    Log.i("LBP", "actualización instalada");
                } else if (st == PackageInstaller.STATUS_FAILURE_ABORTED) {
                    state = AVAILABLE;   // el usuario canceló: se puede volver a intentar
                } else {
                    fail("install failed (" + in.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE) + ")");
                }
            }
        };
        IntentFilter f = new IntentFilter(ACTION);
        if (Build.VERSION.SDK_INT >= 33) ctx.registerReceiver(r, f, Context.RECEIVER_NOT_EXPORTED);
        else ctx.registerReceiver(r, f);
    }
}
