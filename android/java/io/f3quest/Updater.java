package io.f3quest;

import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.os.Build;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Set;

/**
 * Busca la última versión en las releases públicas de GitHub, la descarga, la comprueba y la pasa al instalador de
 * Android, que la pone encima (partidas y ajustes se quedan). Sin claves ni cuenta. Solo lo usa UpdateActivity, cuando
 * el usuario pulsa Update: la app no se conecta a internet en ningún otro momento (la prueba del
 * cooperativo no sale de la wifi de casa).
 */
final class Updater {
    // La lista entera y no "latest", que se salta las marcadas como prerelease
    private static final String RELEASES = "https://api.github.com/repos/Trastorillo/F3Quest/releases?per_page=30";
    private static final String DOWNLOADS = "https://github.com/Trastorillo/F3Quest/releases/download/";
    private static final String ASSET = "F3quest.apk";  // las de antes, F3Quest.apk: se compara sin mayúsculas
    private static final long MAX_APK = 500L << 20;

    static final class Release {
        String version, url, sha256;
        long size;
    }

    /** Un fallo que se le puede enseñar al usuario tal cual (en inglés, como toda la app). */
    static final class Problem extends Exception {
        Problem(String text) {
            super(text);
        }
    }

    interface Progress {
        /** false: se ha cancelado. */
        boolean at(long done, long total);
    }

    private final Context ctx;
    /** La sesión del instalador en marcha: los avisos de otras (al borrarlas avisan) no cuentan. */
    volatile int session = -1;

    Updater(Context ctx) {
        this.ctx = ctx.getApplicationContext();
    }

    String installedVersion() {
        try {
            return ctx.getPackageManager().getPackageInfo(ctx.getPackageName(), 0).versionName;
        } catch (PackageManager.NameNotFoundException e) {
            throw new IllegalStateException(e);
        }
    }

    private static HttpURLConnection open(String url) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        c.setConnectTimeout(15000);
        c.setReadTimeout(20000);
        c.setUseCaches(false);
        c.setRequestProperty("User-Agent", "F3Quest");  // GitHub pide uno; el de Android llevaría el modelo de las gafas
        return c;
    }

    /** La versión más nueva publicada con su APK, o null si la instalada ya lo es. */
    Release newer() throws IOException, Problem {
        HttpURLConnection c = open(RELEASES);
        String json;
        try {
            c.setRequestProperty("Accept", "application/vnd.github+json");
            int code = c.getResponseCode();
            if (code == 403 || code == 429) throw new Problem("GitHub is not taking more requests right now. Try again in an hour.");
            if (code != 200) throw new Problem("GitHub did not return the list of versions (error " + code + "). Try again later.");
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            try (InputStream in = c.getInputStream()) {
                byte[] buf = new byte[16384];
                for (int n; (n = in.read(buf)) > 0; ) {
                    out.write(buf, 0, n);
                    if (out.size() > 8 << 20) throw new Problem("GitHub returned something unexpected. Try again later.");
                }
            }
            json = out.toString("UTF-8");
        } finally {
            c.disconnect();
        }
        Release best = null;
        try {
            JSONArray list = new JSONArray(json);
            for (int i = 0; i < list.length(); ++i) {
                JSONObject r = list.getJSONObject(i);
                String tag = r.optString("tag_name");
                if (r.optBoolean("draft") || !Version.valid(tag)) continue;
                if (best != null && Version.compare(tag, best.version) <= 0) continue;
                JSONArray assets = r.optJSONArray("assets");
                for (int k = 0; assets != null && k < assets.length(); ++k) {
                    JSONObject a = assets.getJSONObject(k);
                    String url = a.optString("browser_download_url");
                    long size = a.optLong("size");
                    if (!ASSET.equalsIgnoreCase(a.optString("name")) || !"uploaded".equals(a.optString("state", "uploaded"))
                        || !url.startsWith(DOWNLOADS) || size <= 0 || size > MAX_APK) continue;
                    best = new Release();
                    best.version = Version.clean(tag);
                    best.url = url;
                    best.size = size;
                    String digest = a.isNull("digest") ? "" : a.optString("digest");
                    best.sha256 = digest.startsWith("sha256:") ? digest.substring(7) : null;
                    break;
                }
            }
        } catch (JSONException e) {
            throw new Problem("GitHub returned something unexpected. Try again later.");
        }
        if (best == null) throw new Problem("No version to download was found on GitHub.");
        String mine = installedVersion();
        return !Version.valid(mine) || Version.compare(best.version, mine) > 0 ? best : null;
    }

    private File dir() {
        return new File(ctx.getCacheDir(), "update");
    }

    /** Borra lo que quede de otra vez: descargas y sesiones del instalador sin acabar. */
    void clean() {
        session = -1;
        File[] old = dir().listFiles();
        if (old != null) for (File f : old) f.delete();
        PackageInstaller pi = ctx.getPackageManager().getPackageInstaller();
        for (PackageInstaller.SessionInfo s : pi.getMySessions()) {
            try {
                pi.abandonSession(s.getSessionId());
            } catch (RuntimeException ignored) {  // ya no estaba
            }
        }
    }

    /** Descarga y comprueba. Devuelve null si se cancela. */
    File download(Release r, Progress progress) throws IOException, Problem {
        clean();
        File dir = dir();
        dir.mkdirs();
        // La descarga, la copia del instalador y la app ya instalada, con sus librerías
        long need = r.size * 4 + (32L << 20);
        if (dir.getUsableSpace() < need)
            throw new Problem("Not enough free space. Free up at least " + ((need >> 20) + 1) + " MB and try again.");
        File apk = new File(dir, ASSET);
        MessageDigest sha;
        try {
            sha = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
        HttpURLConnection c = open(r.url);
        long done = 0;
        try {
            int code = c.getResponseCode();
            if (code != 200) throw new Problem("The download failed (error " + code + "). Try again later.");
            try (InputStream in = c.getInputStream(); OutputStream out = new FileOutputStream(apk)) {
                byte[] buf = new byte[65536];
                for (int n; (n = in.read(buf)) > 0; ) {
                    done += n;
                    if (done > r.size) break;
                    out.write(buf, 0, n);
                    sha.update(buf, 0, n);
                    if (!progress.at(done, r.size)) return null;
                }
            }
        } finally {
            c.disconnect();
        }
        StringBuilder hex = new StringBuilder();
        for (byte b : sha.digest()) hex.append(String.format("%02x", b));
        if (done != r.size || (r.sha256 != null && !r.sha256.equalsIgnoreCase(hex.toString())))
            throw new Problem("The download is incomplete or damaged. Nothing was installed. Try again.");
        check(apk);
        return apk;
    }

    /** Que sea esta app, con la misma firma y más nueva. Android lo vuelve a mirar al instalar. */
    @SuppressWarnings("deprecation")  // GET_SIGNATURES: por si un Android no da signingInfo de un fichero
    private void check(File apk) throws Problem {
        PackageManager pm = ctx.getPackageManager();
        int flags = PackageManager.GET_SIGNING_CERTIFICATES | PackageManager.GET_SIGNATURES;
        PackageInfo next = pm.getPackageArchiveInfo(apk.getPath(), flags), mine;
        try {
            mine = pm.getPackageInfo(ctx.getPackageName(), flags);
        } catch (PackageManager.NameNotFoundException e) {
            throw new IllegalStateException(e);
        }
        if (next == null || !ctx.getPackageName().equals(next.packageName))
            throw new Problem("The downloaded file is not F3Quest. Nothing was installed.");
        Set<Signature> a = signers(mine), b = signers(next);
        if (a.isEmpty() || !a.equals(b))
            throw new Problem("The downloaded file is not signed with the same key as this app. Nothing was installed.");
        if (next.getLongVersionCode() <= mine.getLongVersionCode())
            throw new Problem("The downloaded file is not newer than this version. Nothing was installed.");
    }

    @SuppressWarnings("deprecation")
    private static Set<Signature> signers(PackageInfo p) {
        Signature[] s = p.signingInfo != null ? p.signingInfo.getApkContentsSigners() : null;
        if (s == null || s.length == 0) s = p.signatures;
        return s == null ? new HashSet<>() : new HashSet<>(Arrays.asList(s));
    }

    /**
     * Pasa el APK al instalador; el resultado llega a UpdateActivity.Result. Se pide sin confirmación (desde Android 12
     * una app puede ponerse al día a sí misma), pero el sistema puede pedirla igual: STATUS_PENDING_USER_ACTION.
     */
    void install(File apk) throws IOException {
        PackageInstaller pi = ctx.getPackageManager().getPackageInstaller();
        PackageInstaller.SessionParams p = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        p.setAppPackageName(ctx.getPackageName());
        p.setSize(apk.length());
        if (Build.VERSION.SDK_INT >= 31) p.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED);
        int id = pi.createSession(p);
        session = id;
        boolean sent = false;
        try (PackageInstaller.Session s = pi.openSession(id)) {
            try (InputStream in = new FileInputStream(apk); OutputStream out = s.openWrite(ASSET, 0, apk.length())) {
                byte[] buf = new byte[65536];
                for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
                s.fsync(out);
            }
            // Mutable: el instalador mete dentro el resultado
            int flags = PendingIntent.FLAG_UPDATE_CURRENT | (Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0);
            Intent result = new Intent(ctx, UpdateActivity.Result.class);
            s.commit(PendingIntent.getBroadcast(ctx, id, result, flags).getIntentSender());
            sent = true;
        } finally {
            if (!sent) pi.abandonSession(id);
        }
    }
}
