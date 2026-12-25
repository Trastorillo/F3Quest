package io.f3quest;

import android.app.Activity;
import android.app.Application;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;

/**
 * Al salir del juego, sin otra pantalla nuestra abierta, se cierra también el proceso: Android lo deja vivo con toda su memoria
 * (más de 1 GB) y la vez siguiente empezaría con restos de la anterior.
 */
public class F3App extends Application implements Application.ActivityLifecycleCallbacks {
    private final Handler main = new Handler(Looper.getMainLooper());
    private int alive;

    @Override
    public void onCreate() {
        super.onCreate();
        registerActivityLifecycleCallbacks(this);
    }

    @Override
    public void onActivityCreated(Activity a, Bundle saved) {
        ++alive;
    }

    @Override
    public void onActivityDestroyed(Activity a) {
        --alive;
        // Un momento después, para que Android sepa que la pantalla se ha cerrado bien. Si entretanto se abre otra, nada
        if (alive == 0 && a instanceof VrActivity && a.isFinishing())
            main.postDelayed(() -> {
                if (alive == 0) Process.killProcess(Process.myPid());
            }, 1000);
    }

    @Override public void onActivityStarted(Activity a) {}
    @Override public void onActivityResumed(Activity a) {}
    @Override public void onActivityPaused(Activity a) {}
    @Override public void onActivityStopped(Activity a) {}
    @Override public void onActivitySaveInstanceState(Activity a, Bundle out) {}
}
