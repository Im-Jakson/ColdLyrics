#include "Net.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

#include "Common.hpp"

namespace cl {
namespace {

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

// Describes and clears a pending Java exception. Returns an empty string if none.
std::string takeException(JNIEnv* env) {
    if (!env->ExceptionCheck()) return {};
    jthrowable ex = env->ExceptionOccurred();
    env->ExceptionClear();
    std::string msg = "java exception";
    if (ex) {
        jclass cls = env->GetObjectClass(ex);
        jmethodID toString = cls ? env->GetMethodID(cls, "toString", "()Ljava/lang/String;") : nullptr;
        if (toString) {
            auto s = static_cast<jstring>(env->CallObjectMethod(ex, toString));
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else if (s) {
                if (const char* utf = env->GetStringUTFChars(s, nullptr)) {
                    msg = utf;
                    env->ReleaseStringUTFChars(s, utf);
                }
                env->DeleteLocalRef(s);
            }
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        if (cls) env->DeleteLocalRef(cls);
        env->DeleteLocalRef(ex);
    }
    return msg;
}

bool looksLikeTimeout(const std::string& msg) {
    return msg.find("imeout") != std::string::npos || msg.find("timed out") != std::string::npos;
}

}  // namespace

HttpResponse httpGet(JavaVM* vm, const std::string& url, int timeoutMs, size_t maxBytes) {
    HttpResponse res;
    EnvScope scope(vm);
    JNIEnv* env = scope.env();
    if (!env) {
        res.error = "no JNI environment";
        return res;
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs * 2);

    auto fail = [&](const char* step) {
        std::string ex = takeException(env);
        res.error = std::string(step) + (ex.empty() ? "" : ": " + ex);
        res.timeout = looksLikeTimeout(ex);
        return res;
    };

    Local<jclass> urlCls(env, env->FindClass("java/net/URL"));
    Local<jclass> connCls(env, env->FindClass("java/net/HttpURLConnection"));
    Local<jclass> streamCls(env, env->FindClass("java/io/InputStream"));
    if (!urlCls || !connCls || !streamCls) return fail("find classes");

    jmethodID urlInit = env->GetMethodID(urlCls.get(), "<init>", "(Ljava/lang/String;)V");
    jmethodID openConn = env->GetMethodID(urlCls.get(), "openConnection", "()Ljava/net/URLConnection;");
    jmethodID setConnTimeout = env->GetMethodID(connCls.get(), "setConnectTimeout", "(I)V");
    jmethodID setReadTimeout = env->GetMethodID(connCls.get(), "setReadTimeout", "(I)V");
    jmethodID setMethod = env->GetMethodID(connCls.get(), "setRequestMethod", "(Ljava/lang/String;)V");
    jmethodID setProp =
        env->GetMethodID(connCls.get(), "setRequestProperty", "(Ljava/lang/String;Ljava/lang/String;)V");
    jmethodID setRedirects = env->GetMethodID(connCls.get(), "setInstanceFollowRedirects", "(Z)V");
    jmethodID getCode = env->GetMethodID(connCls.get(), "getResponseCode", "()I");
    jmethodID getIn = env->GetMethodID(connCls.get(), "getInputStream", "()Ljava/io/InputStream;");
    jmethodID getErr = env->GetMethodID(connCls.get(), "getErrorStream", "()Ljava/io/InputStream;");
    jmethodID disconnect = env->GetMethodID(connCls.get(), "disconnect", "()V");
    jmethodID readBuf = env->GetMethodID(streamCls.get(), "read", "([B)I");
    jmethodID closeStream = env->GetMethodID(streamCls.get(), "close", "()V");
    if (!urlInit || !openConn || !setConnTimeout || !setReadTimeout || !setMethod || !setProp ||
        !setRedirects || !getCode || !getIn || !getErr || !disconnect || !readBuf || !closeStream) {
        return fail("resolve methods");
    }

    Local<jstring> jurl(env, env->NewStringUTF(url.c_str()));
    if (!jurl) return fail("new url string");
    Local<jobject> urlObj(env, env->NewObject(urlCls.get(), urlInit, jurl.get()));
    if (!urlObj || env->ExceptionCheck()) return fail("new URL");

    Local<jobject> conn(env, env->CallObjectMethod(urlObj.get(), openConn));
    if (!conn || env->ExceptionCheck()) return fail("open connection");

    auto closeConn = [&]() {
        env->CallVoidMethod(conn.get(), disconnect);
        if (env->ExceptionCheck()) env->ExceptionClear();
    };

    env->CallVoidMethod(conn.get(), setConnTimeout, static_cast<jint>(timeoutMs));
    env->CallVoidMethod(conn.get(), setReadTimeout, static_cast<jint>(timeoutMs));
    env->CallVoidMethod(conn.get(), setRedirects, JNI_TRUE);
    {
        Local<jstring> get(env, env->NewStringUTF("GET"));
        env->CallVoidMethod(conn.get(), setMethod, get.get());
        Local<jstring> k1(env, env->NewStringUTF("User-Agent"));
        Local<jstring> v1(env, env->NewStringUTF("ColdLyrics/1.1 (LeviLauncher Android mod)"));
        env->CallVoidMethod(conn.get(), setProp, k1.get(), v1.get());
        Local<jstring> k2(env, env->NewStringUTF("Accept"));
        Local<jstring> v2(env, env->NewStringUTF("application/json"));
        env->CallVoidMethod(conn.get(), setProp, k2.get(), v2.get());
    }
    if (env->ExceptionCheck()) {
        closeConn();
        return fail("configure connection");
    }

    const jint status = env->CallIntMethod(conn.get(), getCode);
    if (env->ExceptionCheck()) {
        fail("request");
        closeConn();
        return res;
    }
    res.status = static_cast<int>(status);

    Local<jobject> stream(env, env->CallObjectMethod(conn.get(), status >= 400 ? getErr : getIn));
    if (env->ExceptionCheck()) {
        fail("open stream");
        closeConn();
        return res;
    }

    if (stream) {
        Local<jbyteArray> buffer(env, env->NewByteArray(8192));
        std::string chunk(8192, '\0');
        while (buffer) {
            if (std::chrono::steady_clock::now() > deadline) {
                res.timeout = true;
                res.error = "overall deadline exceeded";
                break;
            }
            const jint n = env->CallIntMethod(stream.get(), readBuf, buffer.get());
            if (env->ExceptionCheck()) {
                fail("read");
                break;
            }
            if (n < 0) break;
            if (n == 0) continue;
            env->GetByteArrayRegion(buffer.get(), 0, n, reinterpret_cast<jbyte*>(chunk.data()));
            const size_t room = maxBytes > res.body.size() ? maxBytes - res.body.size() : 0;
            res.body.append(chunk.data(), std::min<size_t>(static_cast<size_t>(n), room));
            if (static_cast<size_t>(n) > room) {
                res.truncated = true;
                break;
            }
        }
        env->CallVoidMethod(stream.get(), closeStream);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    closeConn();

    res.ok = res.error.empty() || (res.status != 0 && !res.timeout);
    if (res.timeout) res.ok = false;
    return res;
}

bool getDisplaySize(JavaVM* vm, int& width, int& height) {
    EnvScope scope(vm);
    JNIEnv* env = scope.env();
    if (!env) return false;

    Local<jclass> resCls(env, env->FindClass("android/content/res/Resources"));
    Local<jclass> dmCls(env, env->FindClass("android/util/DisplayMetrics"));
    if (!resCls || !dmCls) {
        takeException(env);
        return false;
    }
    jmethodID getSystem =
        env->GetStaticMethodID(resCls.get(), "getSystem", "()Landroid/content/res/Resources;");
    jmethodID getMetrics =
        env->GetMethodID(resCls.get(), "getDisplayMetrics", "()Landroid/util/DisplayMetrics;");
    jfieldID wField = env->GetFieldID(dmCls.get(), "widthPixels", "I");
    jfieldID hField = env->GetFieldID(dmCls.get(), "heightPixels", "I");
    if (!getSystem || !getMetrics || !wField || !hField) {
        takeException(env);
        return false;
    }
    Local<jobject> resources(env, env->CallStaticObjectMethod(resCls.get(), getSystem));
    if (!resources || env->ExceptionCheck()) {
        takeException(env);
        return false;
    }
    Local<jobject> metrics(env, env->CallObjectMethod(resources.get(), getMetrics));
    if (!metrics || env->ExceptionCheck()) {
        takeException(env);
        return false;
    }
    int w = env->GetIntField(metrics.get(), wField);
    int h = env->GetIntField(metrics.get(), hField);
    if (w <= 0 || h <= 0) return false;
    if (w < h) std::swap(w, h);  // the game always runs in landscape
    width = w;
    height = h;
    return true;
}

}  // namespace cl
