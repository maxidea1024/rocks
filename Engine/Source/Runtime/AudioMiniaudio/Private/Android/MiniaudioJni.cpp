#include "MiniaudioJni.h"

#include <pthread.h>

namespace rocks::audio::miniaudio_support {

namespace {

// JNI 지역 참조 칸이다(한 호출에서 만드는 지역 참조 상한).
constexpr jint LocalFrameCapacity = 16;

// 이 모듈이 JVM에 붙인 스레드가 끝날 때 떼는 pthread key다(붙인 채 끝나면 JVM이 프로세스를
// 끝낸다). 값은 JavaVM*다.
pthread_key_t attachKey;
pthread_once_t attachKeyOnce = PTHREAD_ONCE_INIT;

void DetachAtThreadExit(void* vm) noexcept {
    (void)static_cast<JavaVM*>(vm)->DetachCurrentThread();
}

void CreateAttachKey() noexcept {
    (void)pthread_key_create(&attachKey, &DetachAtThreadExit);
}

} // namespace

JniScope::JniScope(ANativeActivity* activity) noexcept {
    if (activity == nullptr || activity->vm == nullptr) {
        return;
    }

    JavaVM* vm = activity->vm;
    void* env = nullptr;
    const jint got = vm->GetEnv(&env, JNI_VERSION_1_6);
    if (got == JNI_EDETACHED) {
        JNIEnv* attachedEnv = nullptr;
        if (vm->AttachCurrentThread(&attachedEnv, nullptr) != JNI_OK) {
            return;
        }

        (void)pthread_once(&attachKeyOnce, &CreateAttachKey);
        (void)pthread_setspecific(attachKey, vm);
        env = attachedEnv;
    } else if (got != JNI_OK) {
        return;
    }

    JNIEnv* candidate = static_cast<JNIEnv*>(env);
    if (candidate->PushLocalFrame(LocalFrameCapacity) != 0) {
        candidate->ExceptionClear();
        return;
    }

    env_ = candidate;
}

JniScope::~JniScope() noexcept {
    if (env_ != nullptr) {
        (void)env_->PopLocalFrame(nullptr);
    }
}

// JNI 호출 뒤 Java 예외가 있으면 지우고 false다.
bool NoException(JNIEnv* env) noexcept {
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }

    return true;
}

} // namespace rocks::audio::miniaudio_support
