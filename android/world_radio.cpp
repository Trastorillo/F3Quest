#include "world_radio.h"

WorldRadio::~WorldRadio() {
    if (me_) env_->DeleteGlobalRef(me_);
}

bool WorldRadio::ok() {
    if (!env_->ExceptionCheck()) return true;
    env_->ExceptionClear();
    return false;
}

bool WorldRadio::init(JNIEnv* env, jobject activity) {
    if (tried_) return me_ != nullptr;
    tried_ = true, env_ = env;
    // Como en relay_android.cpp: la clase la da la actividad
    jclass act = env->GetObjectClass(activity);
    jmethodID make = env->GetMethodID(act, "worldRadio", "()Lio/f3quest/WorldRadio;");
    jobject r = make ? env->CallObjectMethod(activity, make) : nullptr;
    env->DeleteLocalRef(act);
    if (!ok() || !r) return false;
    jclass c = env->GetObjectClass(r);
    look_ = env->GetMethodID(c, "look", "(Ljava/lang/String;)V");
    list_ = env->GetMethodID(c, "list", "()Ljava/lang/String;");
    play_ = env->GetMethodID(c, "play", "(Ljava/lang/String;)V");
    stop_ = env->GetMethodID(c, "stop", "()V");
    state_ = env->GetMethodID(c, "state", "()I");
    name_ = env->GetMethodID(c, "name", "()Ljava/lang/String;");
    volume_ = env->GetMethodID(c, "volume", "(FF)V");
    env->DeleteLocalRef(c);
    if (ok()) me_ = env->NewGlobalRef(r);
    env->DeleteLocalRef(r);
    return me_ != nullptr;
}

void WorldRadio::call(jmethodID m, const std::string& s) {
    if (!me_) return;
    jstring j = env_->NewStringUTF(s.c_str());
    env_->CallVoidMethod(me_, m, j);
    env_->DeleteLocalRef(j);
    ok();
}

std::string WorldRadio::text(jmethodID m) {
    if (!me_) return {};
    auto j = static_cast<jstring>(env_->CallObjectMethod(me_, m));
    if (!ok() || !j) return {};
    std::string out;
    if (const char* c = env_->GetStringUTFChars(j, nullptr)) out = c, env_->ReleaseStringUTFChars(j, c);
    env_->DeleteLocalRef(j);
    return out;
}

void WorldRadio::look(const std::string& code) { call(look_, code); }
std::string WorldRadio::list() { return text(list_); }
void WorldRadio::play(const std::string& id) { call(play_, id); }
void WorldRadio::stop() {
    if (me_) env_->CallVoidMethod(me_, stop_), ok();
}
int WorldRadio::state() {
    if (!me_) return 0;
    const int s = env_->CallIntMethod(me_, state_);
    return ok() ? s : 0;
}
std::string WorldRadio::name() { return text(name_); }
void WorldRadio::volume(float left, float right) {
    if (me_) env_->CallVoidMethod(me_, volume_, jfloat(left), jfloat(right)), ok();
}
