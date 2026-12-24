#include "relay_android.h"

namespace {

class JavaPipe : public f3net::Pipe {
public:
    JavaPipe(JNIEnv* env, jobject socket) : env_(env), me_(env->NewGlobalRef(socket)) {
        jclass c = env->GetObjectClass(socket);
        open_ = env->GetMethodID(c, "open", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
        close_ = env->GetMethodID(c, "close", "()V");
        state_ = env->GetMethodID(c, "state", "()I");
        why_ = env->GetMethodID(c, "why", "()I");
        send_ = env->GetMethodID(c, "send", "([B)Z");
        receive_ = env->GetMethodID(c, "receive", "()[B");
        env->DeleteLocalRef(c);
    }
    ~JavaPipe() override {
        close();
        env_->DeleteGlobalRef(me_);
    }
    void open(const std::string& url, const std::string& role, const std::string& key) override {
        jstring s[3] = {env_->NewStringUTF(url.c_str()), env_->NewStringUTF(role.c_str()), env_->NewStringUTF(key.c_str())};
        env_->CallVoidMethod(me_, open_, s[0], s[1], s[2]);
        for (jstring x : s) env_->DeleteLocalRef(x);
        ok();
    }
    void close() override { env_->CallVoidMethod(me_, close_), ok(); }
    State state() override {
        const int s = env_->CallIntMethod(me_, state_);
        return !ok() || s == 0 ? State::kClosed : s == 1 ? State::kOpening : State::kOpen;
    }
    int why() override {
        const int n = env_->CallIntMethod(me_, why_);
        return ok() ? n : 0;
    }
    bool send(const std::vector<uint8_t>& bytes) override {
        jbyteArray a = env_->NewByteArray(jsize(bytes.size()));
        if (!a) return ok(), false;
        env_->SetByteArrayRegion(a, 0, jsize(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
        const bool sent = env_->CallBooleanMethod(me_, send_, a);
        env_->DeleteLocalRef(a);
        return ok() && sent;
    }
    bool receive(Message& out) override {
        auto a = static_cast<jbyteArray>(env_->CallObjectMethod(me_, receive_));
        if (!ok() || !a) return false;
        const jsize n = env_->GetArrayLength(a);  // al menos 1: si es texto
        std::vector<uint8_t> all(static_cast<size_t>(n));
        env_->GetByteArrayRegion(a, 0, n, reinterpret_cast<jbyte*>(all.data()));
        env_->DeleteLocalRef(a);
        out.text = n > 0 && all[0] == 1;
        out.bytes.assign(all.begin() + (n > 0 ? 1 : 0), all.end());
        return true;
    }

private:
    bool ok() {
        if (!env_->ExceptionCheck()) return true;
        env_->ExceptionClear();
        return false;
    }
    JNIEnv* env_;
    jobject me_;
    jmethodID open_, close_, state_, why_, send_, receive_;
};

}  // namespace

std::unique_ptr<f3net::Pipe> makeRelayPipe(JNIEnv* env, jobject activity) {
    // FindClass, en un hilo nativo, no ve las clases de la app: la da la actividad
    jclass act = env->GetObjectClass(activity);
    jmethodID make = env->GetMethodID(act, "relaySocket", "()Lio/f3quest/RelaySocket;");
    jobject s = make ? env->CallObjectMethod(activity, make) : nullptr;
    env->DeleteLocalRef(act);
    if (env->ExceptionCheck()) env->ExceptionClear(), s = nullptr;
    if (!s) return nullptr;
    auto pipe = std::make_unique<JavaPipe>(env, s);
    env->DeleteLocalRef(s);
    return pipe;
}
