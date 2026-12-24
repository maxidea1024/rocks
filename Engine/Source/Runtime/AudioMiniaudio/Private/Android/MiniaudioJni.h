#pragma once

#include <android/native_activity.h>
#include <jni.h>

// 이 모듈의 Android 구현이 함께 쓰는 JNI 도구다.
namespace rocks::audio::miniaudio_support {

// 지금 스레드의 JNIEnv다. 붙어 있지 않으면 붙이고 스레드가 끝날 때 뗀다(매 호출 붙였다 떼면 Java
// Thread 객체가 매번 생긴다). 지역 참조는 한 칸(PushLocalFrame)에 모아 소멸 때 놓는다.
//
// 사용 예:
//   JniScope scope(launch::android::CurrentActivity());
//   if (JNIEnv* env = scope.Env()) { ... }
class JniScope final {
public:
    // activity가 nullptr이거나 JVM에 붙지 못하면 Env가 nullptr이다.
    explicit JniScope(ANativeActivity* activity) noexcept;
    ~JniScope() noexcept;

    JniScope(const JniScope&) = delete;
    JniScope& operator=(const JniScope&) = delete;

    JNIEnv* Env() const noexcept {
        return env_;
    }

private:
    JNIEnv* env_ = nullptr;
};

// JNI 호출 뒤 Java 예외가 있으면 지우고 false다.
bool NoException(JNIEnv* env) noexcept;

} // namespace rocks::audio::miniaudio_support
