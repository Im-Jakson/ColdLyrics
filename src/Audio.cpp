#include "Audio.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>

#include "Common.hpp"
#include "Jni.hpp"

namespace cl {
namespace {

// True (and clears it) when a Java exception is pending.
bool failed(JNIEnv* env) {
    if (!env->ExceptionCheck()) return false;
    env->ExceptionClear();
    return true;
}

// Calls a no-argument void method on the player. Returns false on any failure.
bool callVoid(JNIEnv* env, jobject obj, const char* name) {
    Local<jclass> cls(env, env->GetObjectClass(obj));
    if (!cls) return false;
    jmethodID m = env->GetMethodID(cls.get(), name, "()V");
    if (!m || failed(env)) return false;
    env->CallVoidMethod(obj, m);
    return !failed(env);
}

}  // namespace

void Audio::expect(uint64_t token) {
    release();
    std::lock_guard<std::mutex> lock(mu_);
    expected_ = token;
}

bool Audio::load(uint64_t token, const std::string& path, int64_t& durationMs, std::string& error) {
    EnvScope scope(vm_);
    JNIEnv* env = scope.env();
    if (!env) {
        error = "no JVM";
        return false;
    }

    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        error = "cannot open audio file";
        return false;
    }

    Local<jclass> mpCls(env, env->FindClass("android/media/MediaPlayer"));
    Local<jclass> pfdCls(env, env->FindClass("android/os/ParcelFileDescriptor"));
    if (!mpCls || !pfdCls || failed(env)) {
        ::close(fd);
        error = "MediaPlayer not available";
        return false;
    }
    jmethodID ctor = env->GetMethodID(mpCls.get(), "<init>", "()V");
    jmethodID setSrc = env->GetMethodID(mpCls.get(), "setDataSource", "(Ljava/io/FileDescriptor;)V");
    jmethodID getDur = env->GetMethodID(mpCls.get(), "getDuration", "()I");
    jmethodID setVol = env->GetMethodID(mpCls.get(), "setVolume", "(FF)V");
    jmethodID adopt = env->GetStaticMethodID(pfdCls.get(), "adoptFd", "(I)Landroid/os/ParcelFileDescriptor;");
    jmethodID getFd = env->GetMethodID(pfdCls.get(), "getFileDescriptor", "()Ljava/io/FileDescriptor;");
    if (!ctor || !setSrc || !getDur || !setVol || !adopt || !getFd || failed(env)) {
        ::close(fd);
        error = "MediaPlayer API mismatch";
        return false;
    }

    // adoptFd takes ownership of fd: closing the ParcelFileDescriptor closes it.
    Local<jobject> pfd(env, env->CallStaticObjectMethod(pfdCls.get(), adopt, static_cast<jint>(fd)));
    if (!pfd || failed(env)) {
        ::close(fd);
        error = "cannot wrap file";
        return false;
    }
    Local<jobject> jfd(env, env->CallObjectMethod(pfd.get(), getFd));
    Local<jobject> player(env, env->NewObject(mpCls.get(), ctor));
    if (!jfd || !player || failed(env)) {
        callVoid(env, pfd.get(), "close");
        error = "cannot create player";
        return false;
    }

    env->CallVoidMethod(player.get(), setSrc, jfd.get());
    const bool srcFailed = failed(env);
    callVoid(env, pfd.get(), "close");  // the player keeps its own duplicate
    if (srcFailed) {
        callVoid(env, player.get(), "release");
        error = "unsupported or unreadable audio file";
        return false;
    }
    if (!callVoid(env, player.get(), "prepare")) {
        callVoid(env, player.get(), "release");
        error = "could not decode audio";
        return false;
    }
    const jint dur = env->CallIntMethod(player.get(), getDur);
    if (failed(env)) {
        callVoid(env, player.get(), "release");
        error = "could not read duration";
        return false;
    }

    std::lock_guard<std::mutex> lock(mu_);
    if (token != expected_) {  // a newer selection superseded this load
        callVoid(env, player.get(), "release");
        error = "superseded";
        return false;
    }
    env->CallVoidMethod(player.get(), setVol, volume_, volume_);
    failed(env);
    if (player_) {
        callVoid(env, player_, "release");
        env->DeleteGlobalRef(player_);
    }
    player_ = env->NewGlobalRef(player.get());
    durationMs = dur > 0 ? dur : 0;
    return true;
}

bool Audio::ready() {
    std::lock_guard<std::mutex> lock(mu_);
    return player_ != nullptr;
}

namespace {
// Runs `fn(env, player)` under the lock with an attached thread.
template <typename Fn>
auto withPlayer(JavaVM* vm, std::mutex& mu, jobject& player, Fn fn, decltype(fn(nullptr, nullptr)) fallback) {
    std::lock_guard<std::mutex> lock(mu);
    if (!player) return fallback;
    EnvScope scope(vm);
    if (!scope.env()) return fallback;
    return fn(scope.env(), player);
}
}  // namespace

void Audio::play() {
    withPlayer(vm_, mu_, player_, [](JNIEnv* env, jobject p) { return callVoid(env, p, "start"); }, false);
}

void Audio::pause() {
    withPlayer(vm_, mu_, player_, [](JNIEnv* env, jobject p) { return callVoid(env, p, "pause"); }, false);
}

void Audio::seek(int64_t ms) {
    withPlayer(
        vm_, mu_, player_,
        [ms](JNIEnv* env, jobject p) {
            Local<jclass> cls(env, env->GetObjectClass(p));
            jmethodID m = env->GetMethodID(cls.get(), "seekTo", "(I)V");
            if (!m || failed(env)) return false;
            env->CallVoidMethod(p, m, static_cast<jint>(std::max<int64_t>(0, ms)));
            return !failed(env);
        },
        false);
}

int64_t Audio::positionMs() {
    return withPlayer(
        vm_, mu_, player_,
        [](JNIEnv* env, jobject p) -> int64_t {
            Local<jclass> cls(env, env->GetObjectClass(p));
            jmethodID m = env->GetMethodID(cls.get(), "getCurrentPosition", "()I");
            if (!m || failed(env)) return -1;
            const jint v = env->CallIntMethod(p, m);
            return failed(env) ? -1 : static_cast<int64_t>(v);
        },
        static_cast<int64_t>(-1));
}

bool Audio::playing() {
    return withPlayer(
        vm_, mu_, player_,
        [](JNIEnv* env, jobject p) {
            Local<jclass> cls(env, env->GetObjectClass(p));
            jmethodID m = env->GetMethodID(cls.get(), "isPlaying", "()Z");
            if (!m || failed(env)) return false;
            const jboolean v = env->CallBooleanMethod(p, m);
            return !failed(env) && v == JNI_TRUE;
        },
        false);
}

void Audio::setVolume(float v) {
    v = std::min(1.0f, std::max(0.0f, v));
    {
        std::lock_guard<std::mutex> lock(mu_);
        volume_ = v;
    }
    withPlayer(
        vm_, mu_, player_,
        [v](JNIEnv* env, jobject p) {
            Local<jclass> cls(env, env->GetObjectClass(p));
            jmethodID m = env->GetMethodID(cls.get(), "setVolume", "(FF)V");
            if (!m || failed(env)) return false;
            env->CallVoidMethod(p, m, v, v);
            return !failed(env);
        },
        false);
}

void Audio::release() {
    std::lock_guard<std::mutex> lock(mu_);
    ++expected_;  // any load still in flight is now stale
    if (!player_) return;
    EnvScope scope(vm_);
    if (JNIEnv* env = scope.env()) {
        callVoid(env, player_, "stop");
        callVoid(env, player_, "release");
        env->DeleteGlobalRef(player_);
    }
    player_ = nullptr;
}

}  // namespace cl
