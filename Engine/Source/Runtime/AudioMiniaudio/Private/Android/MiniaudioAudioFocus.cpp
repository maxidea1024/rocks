#include "../MiniaudioAudioFocus.h"

#include "MiniaudioJni.h"

#include <Core/Diagnostics/Log.h>
#include <Launch/AndroidActivity.h>
#include <Platform/AppLifecycle.h>

// Android 오디오 포커스다(Docs/Design/AudioSystem 3.62.6절). Java 쪽 짝은
// Java/com/rocks/audio/AudioFocus.java다. 요청과 놓기를 모두 UI 스레드로 보내므로 부른 차례대로
// 이뤄지고, 결과와 포커스 변경은 앱 수명 큐로 나간다.
namespace rocks::audio::miniaudio_support {

namespace {

constexpr LogCategory LogAudioFocus{"AudioMiniaudio"};

constexpr char AudioFocusClass[] = "com.rocks.audio.AudioFocus";

// AudioManager.AUDIOFOCUS_REQUEST_*다.
constexpr jint RequestGranted = 1;
constexpr jint RequestDelayed = 2;

// AudioManager.AUDIOFOCUS_*다(OnAudioFocusChangeListener가 받는 값).
constexpr jint FocusGain = 1;
constexpr jint FocusLoss = -1;
constexpr jint FocusLossTransient = -2;
constexpr jint FocusLossTransientCanDuck = -3;

// 만든 Java 객체와 함수다. 포커스는 앱에 하나라 프로세스의 모든 엔진이 함께 쓴다.
// UI 스레드에서만 만지고 프로세스 끝까지 둔다.
struct FocusObject {
    jobject object = nullptr;
    jmethodID acquire = nullptr;
    jmethodID release = nullptr;
    // 만들지 못했다. 다시 해도 같으므로 한 번만 시도한다.
    bool failed = false;
};

FocusObject focus;

void JNICALL OnFocusChange(JNIEnv*, jclass, jint change) {
    switch (change) {
    case FocusGain:
        platform::PostAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusGained);
        break;
    case FocusLoss:
        platform::PostAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusLost);
        break;
    case FocusLossTransient:
        platform::PostAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusLostTransient);
        break;
    case FocusLossTransientCanDuck:
        platform::PostAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusDuck);
        break;
    default:
        break;
    }
}

// APK의 dex에 든 AudioFocus 클래스다. native 스레드의 FindClass는 시스템 클래스만 찾고, 액티비티
// 클래스(NativeActivity)도 시스템 것이라 Context.getClassLoader가 주는 앱의 class loader로 찾는다.
jclass LoadFocusClass(JNIEnv* env, jobject activity) noexcept {
    jmethodID getClassLoader = env->GetMethodID(env->GetObjectClass(activity), "getClassLoader",
                                                "()Ljava/lang/ClassLoader;");
    if (!NoException(env) || getClassLoader == nullptr) {
        return nullptr;
    }

    jobject loader = env->CallObjectMethod(activity, getClassLoader);
    if (!NoException(env) || loader == nullptr) {
        return nullptr;
    }

    jmethodID loadClass = env->GetMethodID(env->GetObjectClass(loader), "loadClass",
                                           "(Ljava/lang/String;)Ljava/lang/Class;");
    if (!NoException(env) || loadClass == nullptr) {
        return nullptr;
    }

    jstring name = env->NewStringUTF(AudioFocusClass);
    if (!NoException(env) || name == nullptr) {
        return nullptr;
    }

    auto loaded = static_cast<jclass>(env->CallObjectMethod(loader, loadClass, name));
    return NoException(env) ? loaded : nullptr;
}

bool CreateFocus(JNIEnv* env, jobject activity) noexcept {
    jclass type = LoadFocusClass(env, activity);
    if (type == nullptr) {
        return false;
    }

    const JNINativeMethod natives[] = {
        {"nativeOnFocusChange", "(I)V", reinterpret_cast<void*>(&OnFocusChange)}};
    if (env->RegisterNatives(type, natives, 1) != JNI_OK) {
        (void)NoException(env);
        return false;
    }

    jmethodID constructor = env->GetMethodID(type, "<init>", "(Landroid/content/Context;)V");
    jmethodID acquire = NoException(env) ? env->GetMethodID(type, "acquire", "()I") : nullptr;
    jmethodID release = NoException(env) ? env->GetMethodID(type, "release", "()V") : nullptr;
    if (!NoException(env) || constructor == nullptr || acquire == nullptr || release == nullptr) {
        return false;
    }

    jobject created = env->NewObject(type, constructor, activity);
    if (!NoException(env) || created == nullptr) {
        return false;
    }

    focus.object = env->NewGlobalRef(created);
    focus.acquire = acquire;
    focus.release = release;
    return focus.object != nullptr;
}

void RequestFocusOnUiThread(void*) noexcept {
    ANativeActivity* activity = launch::android::CurrentActivity();
    JniScope scope(activity);
    JNIEnv* env = scope.Env();
    if (env == nullptr || focus.failed) {
        return;
    }

    if (focus.object == nullptr && !CreateFocus(env, activity->clazz)) {
        focus.failed = true;
        Log::Warning(LogAudioFocus,
                     "Audio focus is not available: com.rocks.audio.AudioFocus could not be "
                     "created");
        return;
    }

    const jint result = env->CallIntMethod(focus.object, focus.acquire);
    if (!NoException(env)) {
        Log::Warning(LogAudioFocus, "The audio focus request failed with a Java exception");
    } else if (result == RequestGranted) {
        OnFocusChange(env, nullptr, FocusGain);
    } else if (result == RequestDelayed) {
        // 통화 중이다. 끝나면 FocusGain이 온다.
        OnFocusChange(env, nullptr, FocusLossTransient);
    } else {
        Log::Warning(LogAudioFocus,
                     "The system refused audio focus; other apps may keep playing sound");
    }
}

void ReleaseFocusOnUiThread(void*) noexcept {
    if (focus.object == nullptr) {
        return;
    }

    JniScope scope(launch::android::CurrentActivity());
    if (JNIEnv* env = scope.Env()) {
        env->CallVoidMethod(focus.object, focus.release);
        (void)NoException(env);
    }
}

void RequestFocus(void*) noexcept {
    if (!launch::android::PostToUiThread(&RequestFocusOnUiThread, nullptr)) {
        Log::Warning(LogAudioFocus, "The audio focus request could not reach the UI thread");
    }
}

void ReleaseFocus(void*) noexcept {
    (void)launch::android::PostToUiThread(&ReleaseFocusOnUiThread, nullptr);
}

} // namespace

AudioFocusApi PlatformAudioFocus() noexcept {
    AudioFocusApi api;
    api.request = &RequestFocus;
    api.release = &ReleaseFocus;
    return api;
}

} // namespace rocks::audio::miniaudio_support
