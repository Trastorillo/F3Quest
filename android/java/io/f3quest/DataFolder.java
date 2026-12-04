package io.f3quest;

import android.content.Context;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.util.Log;

import java.io.File;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;

/**
 * La carpeta Data del juego del usuario. Se elige con el selector de Android (Storage Access Framework)
 * o, para pruebas, se copia a la carpeta propia de la app (Android/data/io.f3quest/files/Data).
 * El APK no lleva ningún fichero del juego.
 */
final class DataFolder {
    private static final String TAG = "F3Quest";
    static final String[] REQUIRED = {
        "Fallout3.esm", "Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa",
    };
    private static final String PREFS = "f3quest";
    private static final String KEY_TREE = "tree";
    private static final String KEY_DOC = "doc";

    private final Context ctx;
    private Uri tree;
    private String docId;
    private File localDir;
    private Map<String, String> children;  // nombre en minúsculas -> id de documento

    DataFolder(Context ctx) {
        this.ctx = ctx;
        File ext = ctx.getExternalFilesDir(null);  // también crea la carpeta propia de la app
        if (ext != null) {
            File d = new File(ext, "Data");
            if (new File(d, "Fallout3.esm").isFile()) localDir = d;
            Log.i(TAG, "carpeta propia " + d + (localDir != null ? ": con datos" : ": sin datos"));
        }
        SharedPreferences p = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        String t = p.getString(KEY_TREE, null);
        if (t != null) {
            tree = Uri.parse(t);
            docId = p.getString(KEY_DOC, null);
        }
    }

    /** Guarda la carpeta elegida. Si el usuario eligió la carpeta del juego, baja a su "Data". */
    boolean choose(Uri treeUri) {
        String root = DocumentsContract.getTreeDocumentId(treeUri);
        Map<String, String> kids = list(treeUri, root);
        String id = root;
        if (!kids.containsKey("fallout3.esm") && kids.containsKey("data")) id = kids.get("data");
        Log.i(TAG, "carpeta elegida " + treeUri + " (raíz " + root + "): " + kids.keySet());
        tree = treeUri;
        docId = id;
        children = null;
        Log.i(TAG, "se usa " + id + ": " + kids().keySet());
        ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
            .putString(KEY_TREE, treeUri.toString()).putString(KEY_DOC, id).apply();
        return missing().isEmpty();
    }

    String describe() {
        if (localDir != null) return localDir.getAbsolutePath();
        return tree == null ? null : tree.getLastPathSegment();
    }

    /** Ficheros obligatorios que faltan (vacío si está todo). */
    java.util.List<String> missing() {
        java.util.List<String> out = new java.util.ArrayList<>();
        for (String n : REQUIRED) if (!has(n)) out.add(n);
        return out;
    }

    boolean has(String name) {
        if (localDir != null) return new File(localDir, name).isFile();
        if (tree == null || docId == null) return false;
        return kids().containsKey(name.toLowerCase(Locale.ROOT));
    }

    /** Abre un fichero de Data para leer. Devuelve un descriptor que pasa a ser del código nativo, o -1. */
    int open(String name) {
        try {
            ParcelFileDescriptor pfd;
            if (localDir != null) {
                File f = new File(localDir, name);
                if (!f.isFile()) return -1;
                pfd = ParcelFileDescriptor.open(f, ParcelFileDescriptor.MODE_READ_ONLY);
            } else {
                if (tree == null) {
                    Log.e(TAG, "no hay carpeta Data elegida");
                    return -1;
                }
                String id = kids().get(name.toLowerCase(Locale.ROOT));
                if (id == null) {
                    Log.e(TAG, "no está en la carpeta elegida: " + name);
                    return -1;
                }
                Uri u = DocumentsContract.buildDocumentUriUsingTree(tree, id);
                pfd = ctx.getContentResolver().openFileDescriptor(u, "r");
                if (pfd == null) return -1;
            }
            return pfd.detachFd();
        } catch (Exception e) {
            Log.e(TAG, "no se pudo abrir " + name, e);
            return -1;
        }
    }

    private Map<String, String> kids() {
        if (children == null) children = list(tree, docId);
        return children;
    }

    private Map<String, String> list(Uri treeUri, String parentId) {
        Map<String, String> out = new HashMap<>();
        Uri q = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parentId);
        String[] cols = {DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME};
        try (Cursor c = ctx.getContentResolver().query(q, cols, null, null, null)) {
            while (c != null && c.moveToNext())
                out.put(c.getString(1).toLowerCase(Locale.ROOT), c.getString(0));
        } catch (Exception e) {
            // sin permiso o carpeta desaparecida: se trata como vacía
        }
        return out;
    }
}
