#pragma once
#include <juce_core/juce_core.h>

namespace apex::mobile
{
// JUCE 8's Android tempDirectory is under application data, which may be
// included in backup. Use the platform cache directory for temporary audio.
inline juce::File privateCacheRoot()
{
   #if JUCE_ANDROID
    auto* env = juce::getEnv();
    auto context = juce::getAppContext();
    if (env == nullptr || context.get() == nullptr) return {};
    juce::LocalRef<jclass> contextClass (env->GetObjectClass (context.get()));
    if (contextClass.get() == nullptr || env->ExceptionCheck()) { env->ExceptionClear(); return {}; }
    const auto getCacheDir = env->GetMethodID (contextClass.get(), "getCacheDir", "()Ljava/io/File;");
    if (getCacheDir == nullptr || env->ExceptionCheck()) { env->ExceptionClear(); return {}; }
    juce::LocalRef<jobject> cache (env->CallObjectMethod (context.get(), getCacheDir));
    if (cache.get() == nullptr || env->ExceptionCheck()) { env->ExceptionClear(); return {}; }
    juce::LocalRef<jclass> fileClass (env->GetObjectClass (cache.get()));
    if (fileClass.get() == nullptr || env->ExceptionCheck()) { env->ExceptionClear(); return {}; }
    const auto getAbsolutePath = env->GetMethodID (fileClass.get(), "getAbsolutePath", "()Ljava/lang/String;");
    if (getAbsolutePath == nullptr || env->ExceptionCheck()) { env->ExceptionClear(); return {}; }
    juce::LocalRef<jstring> path ((jstring) env->CallObjectMethod (cache.get(), getAbsolutePath));
    if (path.get() == nullptr || env->ExceptionCheck()) { env->ExceptionClear(); return {}; }
    return juce::File (juce::juceString (path.get()));
   #else
    return juce::File::getSpecialLocation (juce::File::tempDirectory);
   #endif
}

} // namespace apex::mobile
