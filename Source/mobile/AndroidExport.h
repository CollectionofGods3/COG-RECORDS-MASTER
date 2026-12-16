#pragma once
#include "ExportCopy.h"

namespace apex::mobile
{
#if JUCE_ANDROID
// All JNI objects are local to the worker thread that opens/uses/closes them.
// Do not use JUCE 8.0.4's generic content OutputStream here: that adapter's
// write() returns true even when Java write throws, and its flush/close return
// no status. Never delete the URI on failure: ownership is provider-dependent.
class AndroidExportDestination final : public ExportDestination
{
public:
    explicit AndroidExportDestination (const juce::String& uriText) : env (juce::getEnv())
    {
        if (env == nullptr) return;
        auto context = juce::getAppContext();
        if (context.get() == nullptr) return;
        juce::LocalRef<jclass> contextClass (env->GetObjectClass (context.get()));
        if (! ok() || contextClass.get() == nullptr) return;
        auto getResolver = env->GetMethodID (contextClass.get(), "getContentResolver", "()Landroid/content/ContentResolver;");
        if (! ok() || getResolver == nullptr) return;
        resolver = juce::LocalRef<jobject> (env->CallObjectMethod (context.get(), getResolver));
        if (! ok() || resolver.get() == nullptr) return;
        juce::LocalRef<jclass> uriClass (env->FindClass ("android/net/Uri"));
        if (! ok() || uriClass.get() == nullptr) return;
        auto parse = env->GetStaticMethodID (uriClass.get(), "parse", "(Ljava/lang/String;)Landroid/net/Uri;");
        if (! ok() || parse == nullptr) return;
        auto text = juce::javaString (uriText);
        if (! ok() || text.get() == nullptr) return;
        uri = juce::LocalRef<jobject> (env->CallStaticObjectMethod (uriClass.get(), parse, text.get()));
        if (! ok() || uri.get() == nullptr) return;
        juce::LocalRef<jclass> resolverClass (env->GetObjectClass (resolver.get()));
        if (! ok() || resolverClass.get() == nullptr) return;
        juce::LocalRef<jclass> outputClass (env->FindClass ("java/io/OutputStream"));
        if (! ok() || outputClass.get() == nullptr) return;
        writeMethod = env->GetMethodID (outputClass.get(), "write", "([BII)V");
        if (! ok() || writeMethod == nullptr) return;
        flushMethod = env->GetMethodID (outputClass.get(), "flush", "()V");
        if (! ok() || flushMethod == nullptr) return;
        closeOutputMethod = env->GetMethodID (outputClass.get(), "close", "()V");
        if (! ok() || closeOutputMethod == nullptr) return;
        auto open = env->GetMethodID (resolverClass.get(), "openOutputStream", "(Landroid/net/Uri;)Ljava/io/OutputStream;");
        if (! ok() || open == nullptr) return;
        output = juce::LocalRef<jobject> (env->CallObjectMethod (resolver.get(), open, uri.get()));
        if (! ok() || output.get() == nullptr) return;
        bytes = juce::LocalRef<jbyteArray> (env->NewByteArray (65536));
        ready = ok() && bytes.get() != nullptr;
    }
    ~AndroidExportDestination() override
    {
        if (output.get() != nullptr && closeOutputMethod != nullptr) finishWriting();
        if (input.get() != nullptr && closeInputMethod != nullptr) finishReading();
    }
    bool isReady() const { return ready; }
    bool write (const void* data, int size) override
    {
        if (! ready || size <= 0 || size > 65536) return false;
        env->SetByteArrayRegion (bytes.get(), 0, size, static_cast<const jbyte*> (data));
        if (! ok()) return false;
        env->CallVoidMethod (output.get(), writeMethod, bytes.get(), 0, size);
        return ok();
    }
    bool finishWriting() override
    {
        if (output.get() == nullptr || closeOutputMethod == nullptr) return false;
        bool success = ready;
        if (flushMethod != nullptr) { env->CallVoidMethod (output.get(), flushMethod); success = ok() && success; }
        env->CallVoidMethod (output.get(), closeOutputMethod);
        success = ok() && success;
        output = {}; ready = false;
        return success;
    }
    bool beginReading() override
    {
        if (resolver.get() == nullptr || uri.get() == nullptr || bytes.get() == nullptr) return false;
        juce::LocalRef<jclass> resolverClass (env->GetObjectClass (resolver.get()));
        if (! ok() || resolverClass.get() == nullptr) return false;
        juce::LocalRef<jclass> inputClass (env->FindClass ("java/io/InputStream"));
        if (! ok() || inputClass.get() == nullptr) return false;
        readMethod = env->GetMethodID (inputClass.get(), "read", "([BII)I");
        if (! ok() || readMethod == nullptr) return false;
        closeInputMethod = env->GetMethodID (inputClass.get(), "close", "()V");
        if (! ok() || closeInputMethod == nullptr) return false;
        auto open = env->GetMethodID (resolverClass.get(), "openInputStream", "(Landroid/net/Uri;)Ljava/io/InputStream;");
        if (! ok() || open == nullptr) return false;
        input = juce::LocalRef<jobject> (env->CallObjectMethod (resolver.get(), open, uri.get()));
        return ok() && input.get() != nullptr;
    }
    int read (void* data, int size) override
    {
        if (input.get() == nullptr || readMethod == nullptr || size <= 0 || size > 65536) return -2;
        const auto count = env->CallIntMethod (input.get(), readMethod, bytes.get(), 0, size);
        if (! ok()) return -2;
        if (count == -1) return -1;
        if (count <= 0 || count > size) return -2;
        env->GetByteArrayRegion (bytes.get(), 0, count, static_cast<jbyte*> (data));
        return ok() ? count : -2;
    }
    bool finishReading() override
    {
        if (input.get() == nullptr || closeInputMethod == nullptr) return false;
        env->CallVoidMethod (input.get(), closeInputMethod);
        const auto success = ok();
        input = {};
        return success;
    }
private:
    bool ok()
    {
        if (! env->ExceptionCheck()) return true;
        env->ExceptionClear();
        return false;
    }
    JNIEnv* env = nullptr;
    juce::LocalRef<jobject> resolver, uri, output, input;
    juce::LocalRef<jbyteArray> bytes;
    jmethodID writeMethod = nullptr, flushMethod = nullptr, closeOutputMethod = nullptr;
    jmethodID readMethod = nullptr, closeInputMethod = nullptr;
    bool ready = false;
};
#endif
} // namespace apex::mobile
