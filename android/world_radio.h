// Las emisoras de internet de la radio del Vertibird: las busca y las pone WorldRadio.java. Qué se elige, en world/cabin_radio.h
#pragma once
#include <jni.h>

#include <string>

class WorldRadio {
public:
    ~WorldRadio();
    // env: el del hilo del juego, que es el único que la usa. false: no se puede
    bool init(JNIEnv* env, jobject activity);
    void look(const std::string& code);
    std::string list();  // vacía: aún no
    void play(const std::string& id);
    void stop();
    int state();         // como f3::CabinRadio::State
    std::string name();
    void volume(float left, float right);

private:
    bool ok();
    void call(jmethodID m, const std::string& s);
    std::string text(jmethodID m);
    JNIEnv* env_ = nullptr;
    jobject me_ = nullptr;
    bool tried_ = false;
    jmethodID look_, list_, play_, stop_, state_, name_, volume_;
};
