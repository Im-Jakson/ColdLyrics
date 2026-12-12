#pragma once
// Minimal HTTP GET through the JVM (java.net.HttpURLConnection).
// Using the platform stack avoids bundling TLS/HTTP libraries, which keeps the
// .so small and gives us system certificates and proxy settings for free.

#include <jni.h>

#include <cstddef>
#include <string>

namespace cl {

struct HttpResponse {
    bool ok = false;       // request completed and a status code was read
    int status = 0;
    bool timeout = false;  // connect/read timeout or overall deadline hit
    bool truncated = false;
    std::string body;
    std::string error;
};

// Blocking. Call from a worker thread, never from the render/UI thread.
HttpResponse httpGet(JavaVM* vm, const std::string& url, int timeoutMs, size_t maxBytes);

// Physical screen size in pixels (landscape ordered). Returns false on failure.
bool getDisplaySize(JavaVM* vm, int& width, int& height);

}  // namespace cl
