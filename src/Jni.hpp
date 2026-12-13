#pragma once
// Small JNI helpers shared by Net and Audio.

#include <jni.h>

namespace cl {

// Attaches the calling thread to the JVM for the lifetime of the scope.
class EnvScope {
public:
    explicit EnvScope(JavaVM* vm) : vm_(vm) {
        if (!vm_) return;
        const jint r = vm_->GetEnv(reinterpret_cast<void**>(&env_), JNI_VERSION_1_6);
        if (r == JNI_EDETACHED) {
#ifdef __ANDROID__
            if (vm_->AttachCurrentThread(&env_, nullptr) == JNI_OK) {
                attached_ = true;
            } else {
                env_ = nullptr;
            }
#else
            if (vm_->AttachCurrentThread(reinterpret_cast<void**>(&env_), nullptr) == JNI_OK) {
                attached_ = true;
            } else {
                env_ = nullptr;
            }
#endif
        } else if (r != JNI_OK) {
            env_ = nullptr;
        }
    }
    ~EnvScope() {
        if (attached_ && vm_) vm_->DetachCurrentThread();
    }
    EnvScope(const EnvScope&) = delete;
    EnvScope& operator=(const EnvScope&) = delete;

    JNIEnv* env() const { return env_; }

private:
    JavaVM* vm_ = nullptr;
    JNIEnv* env_ = nullptr;
    bool attached_ = false;
};

template <typename T>
class Local {
public:
    Local(JNIEnv* env, T ref) : env_(env), ref_(ref) {}
    ~Local() {
        if (ref_) env_->DeleteLocalRef(ref_);
    }
    Local(const Local&) = delete;
    Local& operator=(const Local&) = delete;
    T get() const { return ref_; }
    explicit operator bool() const { return ref_ != nullptr; }

private:
    JNIEnv* env_;
    T ref_;
};

}  // namespace cl
