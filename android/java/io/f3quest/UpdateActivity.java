package io.f3quest;

import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInstaller;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.provider.Settings;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.io.File;
import java.io.IOException;
import java.util.Locale;

/**
 * Pantalla 2D del botón Update. Se abre desde Ajustes de la pantalla de título o desde la pantalla de inicio, nunca con
 * una partida en marcha: al instalarse, Android cierra la app.
 */
public class UpdateActivity extends Activity {
    /** Viene de las gafas: al volver se abre otra vez la pantalla de título. */
    public static final String EXTRA_FROM_TITLE = "titulo";
    private static final String TAG = "F3Quest";
    private static UpdateActivity current;

    private Updater updater;
    private TextView status;
    private ProgressBar bar;
    private Button action;
    private Job job;
    private Updater.Release waiting;  // versión que espera a que se dé el permiso de instalar

    /** Lo que se está haciendo en otro hilo; cancelado, ya no toca la pantalla ni instala. */
    private static final class Job {
        volatile boolean cancelled;
    }

    /** El resultado del instalador. No exportado: solo llega por el PendingIntent de Updater. */
    public static class Result extends BroadcastReceiver {
        @Override
        public void onReceive(Context c, Intent i) {
            int code = i.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
            Log.i(TAG, "actualización: resultado " + code + " " + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
            if (current != null) current.installResult(code, i);
        }
    }

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        updater = new Updater(this);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(48, 48, 48, 48);
        root.setGravity(Gravity.TOP);
        root.setBackgroundColor(Color.rgb(18, 22, 18));

        TextView title = new TextView(this);
        title.setText("Update");
        title.setTextSize(28);
        title.setTextColor(Color.rgb(120, 255, 140));
        root.addView(title);

        status = new TextView(this);
        status.setTextColor(Color.WHITE);
        status.setTextSize(18);
        status.setPadding(0, 24, 0, 24);
        root.addView(status);

        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        root.addView(bar);

        action = button(root, "");
        button(root, "Back").setOnClickListener(v -> leave());
        setContentView(root);
        current = this;
        check();  // a esta pantalla solo se llega pulsando Update
    }

    private Button button(LinearLayout where, String text) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        where.addView(b);
        return b;
    }

    /** progress: -1 sin barra, -2 en marcha sin saber cuánto, 0 a 100. label null: sin botón. */
    private void show(String text, int progress, String label, Runnable run) {
        status.setText(text);
        bar.setVisibility(progress == -1 ? View.GONE : View.VISIBLE);
        bar.setIndeterminate(progress == -2);
        if (progress >= 0) bar.setProgress(progress);
        action.setVisibility(label == null ? View.GONE : View.VISIBLE);
        action.setText(label);
        action.setOnClickListener(v -> run.run());
        // Que las gafas no se duerman a medias
        if (progress == -1) getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    private interface Work {
        void run(Job j) throws IOException, Updater.Problem;
    }

    private void start(Work w) {
        cancel();
        Job j = job = new Job();
        new Thread(() -> {
            try {
                w.run(j);
            } catch (Updater.Problem e) {
                fail(j, e.getMessage(), e);
            } catch (IOException e) {
                fail(j, "Could not connect, or the connection was lost. Check the headset's Wi-Fi and try again.", e);
            } catch (RuntimeException e) {
                fail(j, "The update failed. Nothing was changed.", e);
            }
        }, "update").start();
    }

    private void cancel() {
        waiting = null;
        if (job != null) job.cancelled = true;
        job = null;
    }

    private void post(Job j, Runnable r) {
        runOnUiThread(() -> {
            if (!j.cancelled) r.run();
        });
    }

    private void fail(Job j, String text, Exception e) {
        Log.e(TAG, "actualización: " + text, e);
        post(j, () -> show(text, -1, "Try again", this::check));
    }

    private void check() {
        show("Looking for updates…", -2, null, null);
        start(j -> {
            Updater.Release r = updater.newer();
            String mine = updater.installedVersion();
            post(j, () -> {
                if (r == null) {
                    show("F3Quest is up to date (version " + mine + ").", -1, "Check again", this::check);
                    return;
                }
                show(String.format(Locale.US, "Version %s is available (%.1f MB). You have %s.\n\n"
                    + "F3Quest will close to install it. When it does, open it again from your library.\n"
                    + "Your saves and settings are kept.", r.version, r.size / 1e6, mine), -1, "Update now", () -> allowThenUpdate(r));
            });
        });
    }

    /** La primera vez Android exige permitir a la app instalar; se da en su pantalla de permisos, no aquí. */
    private void allowThenUpdate(Updater.Release r) {
        if (getPackageManager().canRequestPackageInstalls()) {
            update(r);
            return;
        }
        waiting = r;
        show("First time only: your headset needs your permission for F3Quest to install its own updates.\n\n"
            + "Press Open settings, turn on the permission for F3Quest and come back here. "
            + "The update will then start.", -1, "Open settings", () -> {
                try {
                    startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + getPackageName())));
                } catch (RuntimeException e) {  // sin esa pantalla, que lo pida el instalador
                    Log.e(TAG, "actualización: no se abre el permiso de instalar", e);
                    waiting = null;
                    update(r);
                }
            });
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (waiting == null || !getPackageManager().canRequestPackageInstalls()) return;
        Updater.Release r = waiting;
        waiting = null;
        update(r);
    }

    private void update(Updater.Release r) {
        show("Downloading version " + r.version + "…", 0, null, null);
        start(j -> {
            int[] last = {0};
            File apk = updater.download(r, (done, total) -> {
                int pc = (int) (done * 100 / total);
                if (pc != last[0]) {
                    last[0] = pc;
                    post(j, () -> bar.setProgress(pc));
                }
                return !j.cancelled;
            });
            if (apk == null) return;
            post(j, () -> {
                show("Installing version " + r.version + "…\n\nF3Quest will close. Open it again from your library.", -2, null, null);
                start(k -> {
                    if (!k.cancelled) updater.install(apk);
                });
            });
        });
    }

    private void installResult(int code, Intent i) {
        if (job == null || i.getIntExtra(PackageInstaller.EXTRA_SESSION_ID, -2) != updater.session) return;
        switch (code) {
        case PackageInstaller.STATUS_SUCCESS:  // lo normal es no llegar: Android ya ha cerrado la app
            show("Installed. Close F3Quest and open it again from your library.", -1, null, null);
            return;
        case PackageInstaller.STATUS_PENDING_USER_ACTION: {
            Intent confirm = i.getParcelableExtra(Intent.EXTRA_INTENT);
            // El botón queda puesto: puede que el sistema no avise si se cierra su ventana
            show("Your headset is asking you to confirm the update: choose Update.\n\n"
                + "If you closed that window, press Try again.\n\n"
                + "F3Quest will close when it is installed. Open it again from your library.", -1, "Try again", this::check);
            try {
                if (confirm != null) startActivity(confirm);
            } catch (RuntimeException e) {
                fail(job, "Your headset did not open its confirmation window. Nothing was changed.", e);
            }
            return;
        }
        case PackageInstaller.STATUS_FAILURE_ABORTED:
            show("The update was cancelled. Nothing was changed.", -1, "Try again", this::check);
            return;
        case PackageInstaller.STATUS_FAILURE_STORAGE:
            show("Not enough free space to install the update. Free up some space and try again.", -1, "Try again", this::check);
            return;
        case PackageInstaller.STATUS_FAILURE_BLOCKED:
            show("Your headset blocked the update. Nothing was changed.", -1, "Try again", this::check);
            return;
        default:
            show("Your headset could not install the update (error " + code + "). Nothing was changed.", -1, "Try again", this::check);
        }
    }

    private void leave() {
        cancel();
        if (getIntent().getBooleanExtra(EXTRA_FROM_TITLE, false)) startActivity(new Intent(this, VrActivity.class));
        finish();
    }

    @Override
    public void onBackPressed() {
        leave();
    }

    @Override
    protected void onDestroy() {
        cancel();
        if (current == this) current = null;
        super.onDestroy();
    }
}
