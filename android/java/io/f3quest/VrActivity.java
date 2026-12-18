package io.f3quest;

import android.app.NativeActivity;

/** Parte VR (código nativo con OpenXR). El código nativo le pide aquí los ficheros del usuario. */
public class VrActivity extends NativeActivity {
    private DataFolder data;

    private DataFolder data() {
        if (data == null) data = new DataFolder(this);
        return data;
    }

    /** Llamado desde C++: descriptor de un fichero de Data, o -1 si no está. */
    public int openDataFile(String name) {
        return data().open(name);
    }

    /** Llamado desde C++: ficheros de una subcarpeta de Data (la música suelta). */
    public String[] listDataDir(String path) {
        return data().listDir(path);
    }

    public String getStartCell() {
        return getSharedPreferences("f3quest", MODE_PRIVATE).getString("cell", "Vault101d");
    }

    /** Partida nueva: empieza en el Refugio 101 con la misión del nacimiento (CG00). */
    public boolean getNewGame() {
        return getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("newgame", true);
    }

    /** Seguir la última partida guardada (botón "Continuar"). */
    public boolean getContinue() {
        return getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("continue", false);
    }

    /** Llamado desde C++ al acabar la historia: vuelve a la pantalla de inicio (Partida nueva / Continuar). */
    public boolean backToMenu() {
        runOnUiThread(() -> {
            startActivity(new android.content.Intent(this, SetupActivity.class));
            finish();
        });
        return true;
    }

    public boolean getSeated() {
        return getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("seated", true);
    }

    /** Llamado desde C++ (menú de pausa): cambia entre jugar sentado y de pie, y lo guarda. Devuelve el nuevo. */
    public boolean toggleSeated() {
        boolean v = !getSeated();
        getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("seated", v).apply();
        return v;
    }

    public boolean getSnapTurn() {
        return getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("snap", false);
    }
}
