package io.f3quest;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.os.Environment;
import android.provider.MediaStore;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * Las partidas viven dentro de la aplicación, donde no llega el cable: esto deja una copia de cada una en Download/F3Quest. Las que
 * vinieron de un PC van también como .fos (las deja hechas exportPcSaves, src/world/export_pc.cpp).
 */
final class SaveExport {
    private static final String FOLDER = Environment.DIRECTORY_DOWNLOADS + "/F3Quest";

    private SaveExport() {}

    static String run(Context c) {
        int done = 0, had = 0, bad = 0;
        File dir = new File(c.getFilesDir(), "partidas");
        List<File> all = new ArrayList<>();
        for (File d : new File[] {dir, new File(dir, "pc/salida")}) {
            File[] some = d.listFiles((x, n) -> n.endsWith(d == dir ? ".f3q" : ".fos"));
            if (some != null) all.addAll(Arrays.asList(some));
        }
        SimpleDateFormat when = new SimpleDateFormat("yyyy-MM-dd HH.mm.ss", Locale.ROOT);
        for (File f : all) {
            boolean pc = f.getName().endsWith(".fos");
            // Con la fecha delante: la misma partida no se repite, y guardar encima no pisa la copia de antes
            String name = when.format(new Date(f.lastModified())) + " " + f.getName();
            try {
                if (there(c.getContentResolver(), name, f.length())) had += pc ? 0 : 1;
                else {
                    copy(c.getContentResolver(), f, name);
                    done += pc ? 0 : 1;
                }
            } catch (IOException | RuntimeException e) {
                android.util.Log.e("f3quest", "no se copia la partida a Download", e);
                bad++;
            }
        }
        return done + " " + had + " " + bad;
    }

    private static boolean there(ContentResolver r, String name, long size) {
        String where = MediaStore.MediaColumns.DISPLAY_NAME + "=? AND " + MediaStore.MediaColumns.SIZE + "=? AND " + MediaStore.MediaColumns.RELATIVE_PATH + "=?";
        try (Cursor c = r.query(MediaStore.Downloads.EXTERNAL_CONTENT_URI, new String[] {MediaStore.MediaColumns._ID}, where,
            new String[] {name, String.valueOf(size), FOLDER + "/"}, null)) {
            return c != null && c.moveToFirst();
        }
    }

    private static void copy(ContentResolver r, File from, String name) throws IOException {
        ContentValues v = new ContentValues();
        v.put(MediaStore.MediaColumns.DISPLAY_NAME, name);
        v.put(MediaStore.MediaColumns.MIME_TYPE, "application/octet-stream");
        v.put(MediaStore.MediaColumns.RELATIVE_PATH, FOLDER);
        v.put(MediaStore.MediaColumns.IS_PENDING, 1);
        Uri to = r.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, v);
        if (to == null) throw new IOException("sin sitio en Download");
        boolean ok = false;
        try (InputStream in = new FileInputStream(from); OutputStream out = r.openOutputStream(to)) {
            if (out == null) throw new IOException("no se abre");
            byte[] buf = new byte[1 << 16];
            for (int k; (k = in.read(buf)) > 0; ) out.write(buf, 0, k);
            ok = true;
        } finally {
            if (!ok) r.delete(to, null, null);
        }
        ContentValues end = new ContentValues();
        end.put(MediaStore.MediaColumns.IS_PENDING, 0);
        r.update(to, end, null, null);
    }
}
