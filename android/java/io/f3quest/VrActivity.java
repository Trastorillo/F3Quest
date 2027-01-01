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

    /** Llamado desde C++: las texturas sueltas de Data/Textures, desde esa carpeta; luego se abren por su número. */
    public String[] listTextures() {
        return data().listTextures();
    }

    /** Llamado desde C++, de cualquier hilo: descriptor de la textura de ese número, o -1. */
    public int openTexture(int i) {
        return data().openTexture(i);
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

    /** Empieza en la pantalla de título (como el juego): Continuar, Nueva, Cargar, Ajustes, Créditos y Salir. */
    public boolean getTitleScreen() {
        return getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("title", false);
    }

    /** Prueba del cooperativo, con otras gafas de la misma wifi y sin partida: "host", "guest" o "" si no toca. */
    public String getCoopRole() {
        return getSharedPreferences("f3quest", MODE_PRIVATE).getString("cooprole", "");
    }

    /** Dirección de las otras gafas, si no se encuentran solas. Vacía: buscarlas. */
    public String getCoopAddress() {
        return getSharedPreferences("f3quest", MODE_PRIVATE).getString("friend", "");
    }

    /** Llamado desde C++ (cooperativo por internet): la conexión con el servidor de salas, sin abrir. */
    public RelaySocket relaySocket() {
        return new RelaySocket();
    }

    private WorldRadio radio;

    /** Llamado desde C++ (la radio del Vertibird), una vez. */
    public synchronized WorldRadio worldRadio() {
        if (radio == null) radio = new WorldRadio();
        return radio;
    }

    @Override
    protected void onPause() {
        synchronized (this) {
            if (radio != null) radio.hush(true);
        }
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        synchronized (this) {
            if (radio != null) radio.hush(false);
        }
    }

    private android.net.wifi.WifiManager.WifiLock wifi;
    private android.net.wifi.WifiManager.MulticastLock broadcasts;

    /** Llamado desde C++ (cooperativo): wifi sin ahorro de energía y oyendo los avisos a toda la red. */
    public boolean holdWifi() {
        if (wifi != null) return true;
        try {
            android.net.wifi.WifiManager m = (android.net.wifi.WifiManager) getApplicationContext().getSystemService(WIFI_SERVICE);
            broadcasts = m.createMulticastLock("f3quest");
            broadcasts.acquire();
            wifi = m.createWifiLock(android.net.wifi.WifiManager.WIFI_MODE_FULL_LOW_LATENCY, "f3quest");
            wifi.acquire();
            return true;
        } catch (RuntimeException e) {
            android.util.Log.w("F3Quest", "wifi: " + e);
            return false;
        }
    }

    private android.net.wifi.WifiManager.MulticastLock beacons;

    /** Llamado desde C++ (balizas de ayuda): oír los avisos a toda la red, solo mientras hace falta. */
    public boolean hearBeacons() {
        try {
            if (beacons == null)
                beacons = ((android.net.wifi.WifiManager) getApplicationContext().getSystemService(WIFI_SERVICE)).createMulticastLock("f3quest-beacons");
            beacons.setReferenceCounted(false);
            beacons.acquire();
            return true;
        } catch (RuntimeException e) {
            android.util.Log.w("F3Quest", "wifi: " + e);
            return false;
        }
    }

    public boolean dropBeacons() {
        if (beacons != null && beacons.isHeld()) beacons.release();
        return true;
    }

    @Override
    protected void onDestroy() {
        synchronized (this) {
            if (radio != null) radio.close();
            radio = null;
        }
        dropBeacons();
        if (wifi != null && wifi.isHeld()) wifi.release();
        if (broadcasts != null && broadcasts.isHeld()) broadcasts.release();
        super.onDestroy();
    }

    private volatile boolean micDenied;

    /** Llamado desde C++ (chat de voz): si ya se puede usar el micrófono. */
    public boolean micAllowed() {
        return checkSelfPermission(android.Manifest.permission.RECORD_AUDIO) == android.content.pm.PackageManager.PERMISSION_GRANTED;
    }

    /** Pide el permiso. La respuesta, en micAllowed o en micDenied. */
    public boolean askMic() {
        micDenied = false;
        runOnUiThread(() -> requestPermissions(new String[] {android.Manifest.permission.RECORD_AUDIO}, 1));
        return true;
    }

    public boolean micDenied() {
        return micDenied;
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] names, int[] results) {
        super.onRequestPermissionsResult(code, names, results);
        if (code == 1) micDenied = !micAllowed();
    }

    /** Llamado desde C++ al acabar la historia: vuelve a la pantalla de título, como el juego. */
    public boolean backToMenu() {
        runOnUiThread(() -> {
            getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("title", true)
                .putBoolean("newgame", false).putBoolean("continue", false).apply();
            startActivity(new android.content.Intent(this, VrActivity.class));
            finish();
        });
        return true;
    }

    /** Llamado desde C++ (Ajustes en la pantalla de título): la pantalla 2D de la carpeta Data, giro y postura. */
    public boolean openSettings() {
        return openSetup(SetupActivity.EXTRA_SETTINGS);
    }

    /** Trastorillo, en Megaton: la página del autor, en el navegador de las gafas. */
    public boolean openCoffee() {
        return openPage("https://ko-fi.com/H1K82BZQ35");
    }

    /** Trastorillo otra vez: el GitHub del autor, con sus otros ports. */
    public boolean openPorts() {
        return openPage("https://github.com/Trastorillo");
    }

    /** Report a Problem: el issue de GitHub ya relleno, y el registro en el portapapeles para pegarlo. Lo envía quien juega. */
    public boolean openReport(String url, byte[] log) {
        final String text = new String(log, java.nio.charset.StandardCharsets.UTF_8);
        runOnUiThread(() -> {
            try {
                android.content.ClipboardManager c = (android.content.ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
                c.setPrimaryClip(android.content.ClipData.newPlainText("F3Quest log", text));
            } catch (RuntimeException e) {
                android.util.Log.w("f3quest", "informe: no se puede copiar el registro", e);
            }
        });
        return openPage(url);
    }

    /** El modelo de las gafas y su sistema: "Quest 3S, Android 14". */
    public String headset() {
        return android.os.Build.MODEL + ", Android " + android.os.Build.VERSION.RELEASE;
    }

    private boolean openPage(String url) {
        runOnUiThread(() -> {
            try {
                startActivity(new android.content.Intent(android.content.Intent.ACTION_VIEW, android.net.Uri.parse(url))
                    .addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK));
            } catch (android.content.ActivityNotFoundException e) {
                android.util.Log.w("f3quest", "no hay navegador", e);
            }
        });
        return true;
    }

    private volatile String exported = "";

    /** Export del título: copia las partidas a Download/F3Quest en otro hilo. El resultado, en exported(). */
    public boolean exportSaves() {
        exported = "";
        new Thread(() -> exported = SaveExport.run(this)).start();
        return true;
    }

    /** "copiadas ya_estaban fallidas" cuando acaba; antes, "". */
    public String exported() {
        return exported;
    }

    /** Import Saves del título: la pantalla 2D, eligiendo ya los .fos de un PC. */
    public boolean openImport() {
        return openSetup(SetupActivity.EXTRA_IMPORT);
    }

    private boolean openSetup(String extra) {
        runOnUiThread(() -> {
            android.content.Intent i = new android.content.Intent(this, SetupActivity.class);
            i.putExtra(extra, true);
            startActivity(i);
            finish();
        });
        return true;
    }

    private volatile String newer = "";
    private boolean lookedForUpdate;

    /**
     * Llamado desde C++ en la pantalla de título: la versión más nueva publicada en GitHub, o "" si no la hay o aún no se
     * sabe. Lo mira una vez por arranque, en otro hilo; sin conexión no dice nada.
     */
    public String newVersion() {
        if (!lookedForUpdate) {
            lookedForUpdate = true;
            new Thread(() -> {
                try {
                    Updater.Release r = new Updater(this).newer();
                    android.util.Log.i("f3quest", "actualización: " + (r == null ? "es la última" : "hay la " + r.version));
                    if (r != null) newer = r.version;
                } catch (java.io.IOException | Updater.Problem | RuntimeException e) {
                    android.util.Log.i("f3quest", "actualización: no se ha podido mirar: " + e);
                }
            }, "newer").start();
        }
        return newer;
    }

    /** Llamado desde C++ (Update en Ajustes de la pantalla de título): la pantalla 2D que busca versiones nuevas. */
    public boolean openUpdate() {
        runOnUiThread(() -> {
            startActivity(new android.content.Intent(this, UpdateActivity.class)
                .putExtra(UpdateActivity.EXTRA_FROM_TITLE, true));
            finish();
        });
        return true;
    }

    /** Llamado desde C++ (Salir en la pantalla de título). */
    public boolean quitApp() {
        runOnUiThread(this::finishAndRemoveTask);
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

    /** Llamado desde C++ (menú Ajustes): cambia entre giro suave y a saltos, y lo guarda. Devuelve el nuevo. */
    public boolean toggleSnapTurn() {
        boolean v = !getSnapTurn();
        getSharedPreferences("f3quest", MODE_PRIVATE).edit().putBoolean("snap", v).apply();
        return v;
    }

    public boolean getSnapTurn() {
        return getSharedPreferences("f3quest", MODE_PRIVATE).getBoolean("snap", false);
    }
}
