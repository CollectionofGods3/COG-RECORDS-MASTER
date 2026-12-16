// Compile-only host check of AndroidCache's Android/JNI branch. This uses a
// desktop JDK's JNI headers and deliberately does NOT simulate Android or link
// the app. The Android NDK build and a device test are still required.
#define JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED 1
#define JUCE_STANDALONE_APPLICATION 1
#define JUCE_USE_CURL 0
#include <juce_core/juce_core.h>
#include <jni.h>
#include <juce_core/native/juce_JNIHelpers_android.h>
#undef JUCE_ANDROID
#define JUCE_ANDROID 1
#include "../Source/mobile/AndroidCache.h"
