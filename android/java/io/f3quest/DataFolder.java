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
        dirCache.clear();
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

    /**
     * Abre un fichero de Data para leer. Devuelve un descriptor que pasa a ser del código nativo, o -1.
     * Acepta subcarpetas ("Music/Explore/x.mp3"), sin distinguir mayúsculas.
     */
    int open(String name) {
        if (name.indexOf('/') >= 0) return openNested(name);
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

    // ---- Subcarpetas (la música suelta: Data/Music/...)
    private final Map<String, Map<String, String>> dirCache = new HashMap<>();  // id de carpeta -> hijos

    private Map<String, String> childrenOf(String id) {
        Map<String, String> m = dirCache.get(id);
        if (m == null) {
            m = list(tree, id);
            dirCache.put(id, m);
        }
        return m;
    }

    /** Id de documento de una ruta relativa a Data ("Music/Explore"), o null. */
    private String resolve(String path) {
        if (tree == null || docId == null) return null;
        String id = docId;
        for (String part : path.split("/")) {
            if (part.isEmpty()) continue;
            id = childrenOf(id).get(part.toLowerCase(Locale.ROOT));
            if (id == null) return null;
        }
        return id;
    }

    /** Fichero de la carpeta propia, sin distinguir mayúsculas. */
    private File resolveLocal(String path) {
        File cur = localDir;
        for (String part : path.split("/")) {
            if (part.isEmpty()) continue;
            File next = null;
            File[] kids = cur.listFiles();
            if (kids != null)
                for (File k : kids)
                    if (k.getName().equalsIgnoreCase(part)) { next = k; break; }
            if (next == null) return null;
            cur = next;
        }
        return cur;
    }

    private int openNested(String path) {
        try {
            ParcelFileDescriptor pfd;
            if (localDir != null) {
                File f = resolveLocal(path);
                if (f == null || !f.isFile()) return -1;
                pfd = ParcelFileDescriptor.open(f, ParcelFileDescriptor.MODE_READ_ONLY);
            } else {
                String id = resolve(path);
                if (id == null) return -1;
                pfd = ctx.getContentResolver().openFileDescriptor(DocumentsContract.buildDocumentUriUsingTree(tree, id), "r");
                if (pfd == null) return -1;
            }
            return pfd.detachFd();
        } catch (Exception e) {
            Log.e(TAG, "no se pudo abrir " + path, e);
            return -1;
        }
    }

    // ---- Las texturas del jugador: todas las de Data/Textures, con sus subcarpetas
    private volatile Object[] textures = new Object[0];  // File o Uri de cada una

    String[] listTextures() {
        java.util.List<String> names = new java.util.ArrayList<>();
        java.util.List<Object> where = new java.util.ArrayList<>();
        if (localDir != null) {
            File d = resolveLocal("textures");
            if (d != null && d.isDirectory()) walk(d, "", names, where);
        } else {
            String id = resolve("textures");
            if (id != null) walk(id, "", names, where);
        }
        textures = where.toArray();
        return names.toArray(new String[0]);
    }

    int openTexture(int i) {
        Object[] all = textures;
        if (i < 0 || i >= all.length) return -1;
        try {
            ParcelFileDescriptor pfd = all[i] instanceof File
                ? ParcelFileDescriptor.open((File) all[i], ParcelFileDescriptor.MODE_READ_ONLY)
                : ctx.getContentResolver().openFileDescriptor((Uri) all[i], "r");
            return pfd == null ? -1 : pfd.detachFd();
        } catch (Exception e) {
            return -1;
        }
    }

    private static boolean isTexture(String name) { return name.toLowerCase(Locale.ROOT).endsWith(".dds"); }

    private void walk(File dir, String at, java.util.List<String> names, java.util.List<Object> where) {
        File[] kids = dir.listFiles();
        if (kids == null) return;
        for (File k : kids) {
            if (k.isDirectory()) walk(k, at + k.getName() + "/", names, where);
            else if (isTexture(k.getName())) {
                names.add(at + k.getName());
                where.add(k);
            }
        }
    }

    private void walk(String id, String at, java.util.List<String> names, java.util.List<Object> where) {
        Uri q = DocumentsContract.buildChildDocumentsUriUsingTree(tree, id);
        String[] cols = {DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE};
        java.util.List<String[]> dirs = new java.util.ArrayList<>();
        try (Cursor c = ctx.getContentResolver().query(q, cols, null, null, null)) {
            while (c != null && c.moveToNext()) {
                String name = c.getString(1);
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(c.getString(2))) dirs.add(new String[] {c.getString(0), at + name + "/"});
                else if (isTexture(name)) {
                    names.add(at + name);
                    where.add(DocumentsContract.buildDocumentUriUsingTree(tree, c.getString(0)));
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "no se pudo leer " + at, e);
        }
        for (String[] d : dirs) walk(d[0], d[1], names, where);
    }

    /** Nombres de los ficheros de una carpeta de Data ("Music/Explore"). Vacío si no existe. */
    String[] listDir(String path) {
        java.util.List<String> out = new java.util.ArrayList<>();
        if (localDir != null) {
            File d = resolveLocal(path);
            File[] kids = d == null ? null : d.listFiles();
            if (kids != null)
                for (File k : kids)
                    if (k.isFile()) out.add(k.getName());
        } else {
            String id = resolve(path);
            if (id != null) out.addAll(childrenOf(id).keySet());  // en minúsculas; open() no distingue
        }
        return out.toArray(new String[0]);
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
