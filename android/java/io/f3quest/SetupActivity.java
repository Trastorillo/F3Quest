package io.f3quest;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.List;

/** Pantalla 2D de inicio: pide la carpeta Data del juego del usuario y lanza la parte VR. */
public class SetupActivity extends Activity {
    /** Viene de Ajustes de la pantalla de título: se queda aquí en vez de saltar a las gafas. */
    public static final String EXTRA_SETTINGS = "ajustes";
    private static final int PICK = 1;
    private DataFolder data;
    private TextView status;
    private EditText cell;
    private Button play;
    private Button resume;
    private Button turn;
    private Button posture;
    private Button pick;
    private Button explore;
    private TextView info;
    private boolean sure;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        data = new DataFolder(this);
        SharedPreferences p = getSharedPreferences("f3quest", MODE_PRIVATE);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(48, 48, 48, 48);
        root.setBackgroundColor(Color.rgb(18, 22, 18));

        TextView title = new TextView(this);
        title.setText("F3Quest");
        title.setTextSize(28);
        title.setTextColor(Color.rgb(120, 255, 140));
        root.addView(title);

        info = new TextView(this);
        info.setText("Free engine to play your own copy of Fallout 3 (PC, 1.7.0.3) in VR.\n"
            + "This app does not include any game files: choose the Data folder of your copy.\n"
            + "Required: Fallout3.esm, Fallout - Meshes.bsa, Fallout - Textures.bsa and Fallout - Misc.bsa.");
        info.setTextColor(Color.LTGRAY);
        info.setPadding(0, 16, 0, 8);
        root.addView(info);

        status = new TextView(this);
        status.setTextColor(Color.WHITE);
        status.setPadding(0, 16, 0, 24);
        root.addView(status);

        Button start = button(root, "Play", v -> launchTitle());
        // Atajos sin pasar por la pantalla de título, plegados en Pruebas (más abajo)
        LinearLayout tests = new LinearLayout(this);
        tests.setOrientation(LinearLayout.VERTICAL);
        tests.setVisibility(View.GONE);
        resume = button(tests, "Continue (skip title screen)", v -> launch(true, true));
        play = button(tests, "New game (skip title screen)", v -> {
            // Con partidas guardadas pide otra pulsación: las automáticas se van pisando
            if (hasSaves() && !sure) {
                sure = true;
                play.setText("Start over? Press again (autosaves will be overwritten)");
                return;
            }
            launch(false, true);
        });

        turn = button(root, "", v -> {
            boolean snap = !getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("snap", false);
            getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("snap", snap).apply();
            updateTurn(snap);
        });
        updateTurn(p.getBoolean("snap", false));
        // Cada vez que se abre la app empieza sentado (Trasto juega en el sofá); este botón y el menú de pausa lo
        // cambian solo para esta vez
        getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("seated", true).apply();
        posture = button(root, "", v -> {
            boolean seated = !getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("seated", true);
            getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("seated", seated).apply();
            updatePosture(seated);
        });
        updatePosture(p.getBoolean("seated", true));
        pick = button(root, "Choose the Data folder", v -> {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            startActivityForResult(i, PICK);
        });

        button(root, "Update", v -> startActivity(new Intent(this, UpdateActivity.class)));

        // Para pruebas, plegado: entrar a una celda suelta, sin partida
        TextView more = new TextView(this);
        more.setText("Tests");
        more.setTextColor(Color.GRAY);
        more.setPadding(0, 32, 0, 16);
        more.setOnClickListener(v -> tests.setVisibility(tests.getVisibility() == View.GONE ? View.VISIBLE : View.GONE));
        root.addView(more);
        root.addView(tests);
        TextView cellLabel = new TextView(this);
        cellLabel.setText("Cell (EditorID):");
        cellLabel.setTextColor(Color.LTGRAY);
        tests.addView(cellLabel);
        cell = new EditText(this);
        cell.setSingleLine(true);
        cell.setText(p.getString("cell", "Vault101d"));
        cell.setTextColor(Color.WHITE);
        tests.addView(cell);
        explore = button(tests, "Explore the cell, no game", v -> launch(false, false));

        root.setGravity(Gravity.TOP);
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(Color.rgb(18, 22, 18));
        scroll.addView(root);
        setContentView(scroll);
        play2 = start;
        refresh();
        // Como el juego: con los datos listos, al abrir la app se va directo a la pantalla de título en las gafas
        if (ready() && !getIntent().getBooleanExtra(EXTRA_SETTINGS, false)) launchTitle();
    }

    private Button play2;

    private boolean ready() {
        return data.describe() != null && data.missing().isEmpty();
    }

    private void launchTitle() {
        getSharedPreferences("f3quest", MODE_PRIVATE).edit()
            .putBoolean("title", true).putBoolean("newgame", false).putBoolean("continue", false).apply();
        startActivity(new Intent(this, VrActivity.class));
        finish();
    }

    private Button button(LinearLayout where, String text, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setOnClickListener(l);
        where.addView(b);
        return b;
    }

    private void launch(boolean resumeSave, boolean game) {
        getSharedPreferences("f3quest", MODE_PRIVATE).edit()
            .putString("cell", cell.getText().toString().trim())
            .putBoolean("newgame", game)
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
        posture.setText(seated ? "Posture: seated (view raised to standing height)" : "Posture: standing");
    }

    private void updateTurn(boolean snap) {
        turn.setText(snap ? "Turning: snap (45°)" : "Turning: smooth");
    }

    private void refresh() {
        String where = data.describe();
        List<String> missing = data.missing();
        if (where == null) {
            status.setText("You have not chosen the Data folder yet.");
        } else if (!missing.isEmpty()) {
            status.setText("Missing in " + where + ": " + String.join(", ", missing));
        } else {
            status.setText("Data ready: " + where);
        }
        boolean ready = where != null && missing.isEmpty();
        info.setVisibility(ready ? View.GONE : View.VISIBLE);  // con los datos puestos ya no hace falta explicarlo
        pick.setText(ready ? "Change the Data folder" : "Choose the Data folder");
        play.setEnabled(ready);
        play2.setEnabled(ready);
        explore.setEnabled(ready);
        resume.setEnabled(ready && hasSaves());
        resume.setText(hasSaves() ? "Continue (skip title screen)" : "Continue (no saved games yet)");
    }

    @Override
    protected void onActivityResult(int req, int res, Intent intent) {
        super.onActivityResult(req, res, intent);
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
