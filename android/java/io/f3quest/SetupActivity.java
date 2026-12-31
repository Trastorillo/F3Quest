package io.f3quest;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.view.View;
import android.widget.EditText;

import java.util.List;

/** Pantalla 2D de inicio: pide la carpeta Data del juego del usuario y lanza la parte VR. */
public class SetupActivity extends Activity {
    /** Viene de Ajustes de la pantalla de título: se queda aquí en vez de saltar a las gafas. */
    public static final String EXTRA_SETTINGS = "ajustes";
    /** Viene de Import Saves de la pantalla de título: se eligen los ficheros y se vuelve a las gafas. */
    public static final String EXTRA_IMPORT = "importar";
    private static final int PICK = 1, SAVES = 2;
    private DataFolder data;
    private TermView view;
    private EditText cell;
    private TermView.Key play;
    private TermView.Key resume;
    private TermView.Key turn;
    private TermView.Key posture;
    private TermView.Key pick;
    private TermView.Key explore;
    private TermView.Key saves;
    private TermView.Key host, guest;
    private EditText friend;
    private boolean sure, testsOpen;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        data = new DataFolder(this);
        SharedPreferences p = getSharedPreferences("f3quest", MODE_PRIVATE);

        view = new TermView(this);
        view.screen.title = "F3QUEST";
        view.screen.subtitle = "Free engine to play your own copy of Fallout 3 in VR";
        view.screen.panel = "GAME DATA";

        TermView.Key start = view.button("Play", v -> launchTitle());
        pick = view.button("Choose the Data folder", v -> {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            startActivityForResult(i, PICK);
        });

        saves = view.button("Import PC saves (.fos)", v -> pickSaves());

        turn = view.button("", v -> {
            boolean snap = !getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("snap", false);
            getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("snap", snap).apply();
            updateTurn(snap);
        });
        updateTurn(p.getBoolean("snap", false));
        // Cada vez que se abre la app empieza sentado (lo normal es jugar en el sofá); este botón y el menú de pausa lo
        // cambian solo para esta vez
        getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("seated", true).apply();
        posture = view.button("", v -> {
            boolean seated = !getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("seated", true);
            getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("seated", seated).apply();
            updatePosture(seated);
        });
        updatePosture(p.getBoolean("seated", true));

        view.button("Update", v -> startActivity(new Intent(this, UpdateActivity.class)));

        // Para pruebas, plegado: atajos sin pasar por la pantalla de título y entrar a una celda suelta, sin partida
        TermView.Key more = view.button("Tests", v -> {
            testsOpen = !testsOpen;
            showTests();
        });
        more.item.quiet = true;
        resume = view.button("Continue (skip title screen)", v -> launch(true, true));
        play = view.button("New game (skip title screen)", v -> {
            // Con partidas guardadas pide otra pulsación: las automáticas se van pisando
            if (hasSaves() && !sure) {
                sure = true;
                play.setText("Start over? Press again (autosaves will be overwritten)");
                return;
            }
            launch(false, true);
        });
        cell = entry(p.getString("cell", "Vault101d"), "Cell (EditorID)");
        explore = view.button("Explore the cell, no game", v -> launch(false, false));
        host = view.button("Co-op test: host (your friend comes to this cell)", v -> launchCoop("host"));
        guest = view.button("Co-op test: guest (go to the host's cell)", v -> launchCoop("guest"));
        friend = entry(p.getString("friend", ""), "Friend's address, only if not found (192.168.1.20)");
        showTests();
        view.show(this);
        play2 = start;
        refresh();
        // Como el juego: con los datos listos, al abrir la app se va directo a la pantalla de título en las gafas
        if (getIntent().getBooleanExtra(EXTRA_IMPORT, false)) {
            if (b == null) pickSaves();
        } else if (ready() && !getIntent().getBooleanExtra(EXTRA_SETTINGS, false)) launchTitle();
    }

    /** Uno o varios .fos de un PC, o partidas de aquí sacadas con Export (.f3q): el selector del sistema se abre en Download, que es donde se copian con el cable. */
    private void pickSaves() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        i.putExtra(DocumentsContract.EXTRA_INITIAL_URI,
            DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", "primary:Download"));
        try {
            startActivityForResult(i, SAVES);
        } catch (android.content.ActivityNotFoundException e) {
            saves.setText("This headset has no file picker");
        }
    }

    private long modified(Uri u) {
        String[] want = {DocumentsContract.Document.COLUMN_LAST_MODIFIED};
        try (android.database.Cursor c = getContentResolver().query(u, want, null, null, null)) {
            return c != null && c.moveToFirst() ? c.getLong(0) : 0;
        } catch (RuntimeException e) {
            return 0;
        }
    }

    /** Copia los elegidos a files/importar, el más nuevo el último; la parte nativa los pasa a la lista en el título. */
    private void copySaves(List<Uri> from) {
        saves.setText("Copying...");
        saves.setEnabled(false);
        new Thread(() -> {
            java.util.Map<Uri, Long> when = new java.util.HashMap<>();
            for (Uri u : from) when.put(u, modified(u));
            from.sort(java.util.Comparator.comparing(when::get));
            java.io.File dir = new java.io.File(getFilesDir(), "importar");
            dir.mkdirs();
            int n = 0;
            for (Uri u : from) {
                java.io.File to = new java.io.File(dir, String.format(java.util.Locale.ROOT, "%03d.fos", n));
                java.io.File part = new java.io.File(dir, "copia.tmp");
                try (java.io.InputStream in = getContentResolver().openInputStream(u);
                     java.io.OutputStream out = new java.io.FileOutputStream(part)) {
                    byte[] buf = new byte[1 << 16];
                    long total = 0;
                    for (int k; (k = in.read(buf)) > 0; ) {
                        // Una partida no pasa de unos pocos MB: si han elegido un vídeo, no se copia entero
                        if ((total += k) > 64L << 20) break;
                        out.write(buf, 0, k);
                    }
                } catch (java.io.IOException | RuntimeException e) {
                    android.util.Log.e("f3quest", "no se copia la partida de PC", e);
                    part.delete();
                    continue;
                }
                if (part.renameTo(to)) n++;
            }
            final int copied = n;
            runOnUiThread(() -> {
                saves.setEnabled(true);
                saves.setText(copied == 0 ? "The files could not be read. Try again" : "Import PC saves (.fos)");
                if (copied > 0 && ready() && !isFinishing()) launchTitle();
            });
        }).start();
    }

    private EditText entry(String text, String hint) {
        EditText e = new EditText(this);
        e.setSingleLine(true);
        e.setText(text);
        e.setHint(hint);
        e.setContentDescription(hint);
        e.setTypeface(Typeface.MONOSPACE);
        e.setTextColor(TermScreen.INK);
        e.setHintTextColor(TermScreen.DIM);
        e.setTextSize(TermScreen.BUTTON);
        e.setBackgroundTintList(ColorStateList.valueOf(TermScreen.LINE));
        view.field(e, 60);
        return e;
    }

    private TermView.Key play2;

    private boolean ready() {
        return data.describe() != null && data.missing().isEmpty();
    }

    private void launchTitle() {
        getSharedPreferences("f3quest", MODE_PRIVATE).edit()
            .putBoolean("title", true).putString("cooprole", "").putBoolean("newgame", false).putBoolean("continue", false).apply();
        startActivity(new Intent(this, VrActivity.class));
        finish();
    }

    private void showTests() {
        for (View v : new View[] {resume, play, cell, explore, host, guest, friend}) v.setVisibility(testsOpen ? View.VISIBLE : View.GONE);
    }

    private void launch(boolean resumeSave, boolean game) {
        launch(resumeSave, game, "");
    }

    /** Sala de prueba con otras gafas de la misma wifi, sin partida. */
    private void launchCoop(String role) {
        getSharedPreferences("f3quest", MODE_PRIVATE).edit()
            .putString("friend", friend.getText().toString().trim()).apply();
        launch(false, false, role);
    }

    private void launch(boolean resumeSave, boolean game, String coopRole) {
        getSharedPreferences("f3quest", MODE_PRIVATE).edit()
            .putString("cell", cell.getText().toString().trim())
            .putBoolean("newgame", game).putString("cooprole", coopRole)
            .putBoolean("continue", resumeSave).putBoolean("title", false).apply();
        startActivity(new Intent(this, VrActivity.class));
        finish();
    }

    /** Hay alguna partida guardada (las escribe la parte nativa en files/partidas). */
    private boolean hasSaves() {
        String[] names = new java.io.File(getFilesDir(), "partidas").list();
        if (names == null) return false;
        for (String n : names) if (n.endsWith(".f3q")) return true;
        return false;
    }

    private void updatePosture(boolean seated) {
        posture.setText(seated ? "Posture: Seated" : "Posture: Standing");
    }

    private void updateTurn(boolean snap) {
        turn.setText(snap ? "Turning: Snap 45°" : "Turning: Smooth");
    }

    private void refresh() {
        String where = data.describe();
        List<String> missing = data.missing();
        boolean ready = where != null && missing.isEmpty();
        TermScreen t = view.screen;
        t.warn = where != null && !ready;
        t.headline = where == null ? "Choose your Data folder" : ready ? "Data ready"
            : missing.size() == 1 ? "1 file missing" : missing.size() + " files missing";
        t.lines.clear();
        if (where == null)
            t.lines.add(new TermScreen.Line(null, "This app does not include any game files. Copy the Data folder of your "
                + "Fallout 3 (PC, 1.7.0.3) to the headset and choose it here.", TermScreen.DIM));
        else t.lines.add(new TermScreen.Line(null, where, TermScreen.DIM));
        t.lines.add(new TermScreen.Line(null, "", 0));
        for (String n : DataFolder.REQUIRED) {
            boolean gone = missing.contains(n);
            t.lines.add(new TermScreen.Line(where == null ? "·" : gone ? "--" : "OK", n,
                where == null ? TermScreen.INK : gone ? TermScreen.WARN : TermScreen.INK));
        }
        if (t.warn) {
            t.lines.add(new TermScreen.Line(null, "", 0));
            t.lines.add(new TermScreen.Line(null, "Copy what is missing to that folder, or choose another one.", TermScreen.DIM));
        }
        // Lo que toca hacer ahora es lo que va relleno
        play2.item.primary = ready;
        pick.item.primary = !ready;
        pick.setText(ready ? "Change the Data folder" : "Choose the Data folder");
        play.setEnabled(ready);
        play2.setEnabled(ready);
        explore.setEnabled(ready);
        host.setEnabled(ready);
        guest.setEnabled(ready);
        resume.setEnabled(ready && hasSaves());
        resume.setText(hasSaves() ? "Continue (skip title screen)" : "Continue (no saved games yet)");
        view.changed();
    }

    @Override
    protected void onActivityResult(int req, int res, Intent intent) {
        super.onActivityResult(req, res, intent);
        if (req == SAVES) {
            List<Uri> from = new java.util.ArrayList<>();
            if (res == RESULT_OK && intent != null) {
                android.content.ClipData all = intent.getClipData();
                if (all != null) for (int k = 0; k < all.getItemCount(); ++k) from.add(all.getItemAt(k).getUri());
                else if (intent.getData() != null) from.add(intent.getData());
            }
            if (!from.isEmpty()) copySaves(from);
            else if (getIntent().getBooleanExtra(EXTRA_IMPORT, false) && ready()) launchTitle();  // se lo ha pensado: al título
            return;
        }
        if (req != PICK || res != RESULT_OK || intent == null || intent.getData() == null) return;
        Uri uri = intent.getData();
        try {
            getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException ignored) {
        }
        data = new DataFolder(this);
        data.choose(uri);
        data = new DataFolder(this);
        refresh();
    }
}
