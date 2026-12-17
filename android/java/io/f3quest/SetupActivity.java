package io.f3quest;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.view.Gravity;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.List;

/** Pantalla 2D de inicio: pide la carpeta Data del juego del usuario y lanza la parte VR. */
public class SetupActivity extends Activity {
    private static final int PICK = 1;
    private DataFolder data;
    private TextView status;
    private EditText cell;
    private Button play;
    private Button resume;
    private Button turn;
    private Button posture;
    private Button newGame;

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

        TextView info = new TextView(this);
        info.setText("Motor libre para jugar en VR con tu copia de Fallout 3 (PC, 1.7.0.3).\n"
            + "Esta app no incluye ningún archivo del juego: elige la carpeta Data de tu copia.\n"
            + "Hacen falta: Fallout3.esm, Fallout - Meshes.bsa, Fallout - Textures.bsa y Fallout - Misc.bsa.");
        info.setTextColor(Color.LTGRAY);
        info.setPadding(0, 16, 0, 24);
        root.addView(info);

        Button pick = new Button(this);
        pick.setText("Elegir carpeta Data");
        pick.setOnClickListener(v -> {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            startActivityForResult(i, PICK);
        });
        root.addView(pick);

        status = new TextView(this);
        status.setTextColor(Color.WHITE);
        status.setPadding(0, 16, 0, 16);
        root.addView(status);

        TextView cellLabel = new TextView(this);
        cellLabel.setText("Celda inicial (EditorID):");
        cellLabel.setTextColor(Color.LTGRAY);
        root.addView(cellLabel);
        cell = new EditText(this);
        cell.setSingleLine(true);
        cell.setText(p.getString("cell", "Vault101d"));
        cell.setTextColor(Color.WHITE);
        root.addView(cell);

        newGame = new Button(this);
        updateNewGame(p.getBoolean("newgame", true));
        newGame.setOnClickListener(v -> {
            boolean on = !getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("newgame", true);
            getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("newgame", on).apply();
            updateNewGame(on);
        });
        root.addView(newGame);

        turn = new Button(this);
        updateTurn(p.getBoolean("snap", false));
        turn.setOnClickListener(v -> {
            boolean snap = !getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("snap", false);
            getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("snap", snap).apply();
            updateTurn(snap);
        });
        root.addView(turn);

        posture = new Button(this);
        updatePosture(p.getBoolean("seated", true));
        posture.setOnClickListener(v -> {
            boolean seated = !getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("seated", true);
            getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("seated", seated).apply();
            updatePosture(seated);
        });
        root.addView(posture);

        resume = new Button(this);
        resume.setText("Continuar la última partida guardada");
        resume.setOnClickListener(v -> launch(true));
        root.addView(resume);

        play = new Button(this);
        play.setText("Entrar en VR");
        play.setOnClickListener(v -> launch(false));
        root.addView(play);

        root.setGravity(Gravity.TOP);
        setContentView(root);
        refresh();
    }

    private void launch(boolean resumeSave) {
        getSharedPreferences("f3quest", MODE_PRIVATE).edit()
            .putString("cell", cell.getText().toString().trim())
            .putBoolean("continue", resumeSave).apply();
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

    private void updateNewGame(boolean on) {
        newGame.setText(on ? "Partida nueva: sí (nacimiento en el Refugio 101; ignora la celda)"
                           : "Partida nueva: no (solo explorar la celda inicial)");
    }

    private void updatePosture(boolean seated) {
        posture.setText(seated ? "Postura: sentado (la vista sube a la altura de pie)" : "Postura: de pie");
    }

    private void updateTurn(boolean snap) {
        turn.setText(snap ? "Giro: por saltos (45°)" : "Giro: suave");
    }

    private void refresh() {
        String where = data.describe();
        List<String> missing = data.missing();
        if (where == null) {
            status.setText("Todavía no has elegido la carpeta Data.");
        } else if (!missing.isEmpty()) {
            status.setText("En " + where + " faltan: " + String.join(", ", missing));
        } else {
            status.setText("Datos listos: " + where);
        }
        play.setEnabled(where != null && missing.isEmpty());
        resume.setEnabled(play.isEnabled() && hasSaves());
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
