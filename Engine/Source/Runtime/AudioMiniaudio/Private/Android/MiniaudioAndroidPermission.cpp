#include "../MiniaudioCapturePermission.h"
#include "../MiniaudioSupport.h"

#include <Launch/AndroidActivity.h>
#include <Platform/Atomics.h>

#include <android/native_activity.h>
#include <jni.h>
#include <pthread.h>
#include <string.h>

// Android 마이크 권한이다(Docs/Design/AudioSystem 3.57.45.7절). NativeActivity(hasCode="false")라
// onRequestPermissionsResult를 받을 수 없다. 그래서 권한 창이 액티비티를 pause시키고 닫히면
// resume하는 것으로 답을 판정한다(DecideAndroidMicrophone).
// - query: checkSelfPermission(RECORD_AUDIO)이 GRANTED면 Granted다. 요청 뒤(Pending) pause 계수가
//   요청 때보다 크고 지금 resumed면 Denied다. 그 전에는 Pending이다.
// - request: Pending이면 아무것도 하지 않는다. 액티비티가 resumed가 아니면 NotReady(Android 10+
//   백그라운드 액티비티 시작 제한 — 창이 안 뜨고 돌아올 때의 resume을 답으로 잘못 읽는다).
//   manifest에 선언이 없으면 창 없이 거부되므로 곧바로 Denied다. 그 밖이면 UI 스레드에서
//   Activity.requestPermissions를 부른다. 요청 때의 pause 계수와 resumed 확인은 수명 콜백과 같은 UI
//   스레드에서 한다(창을 띄우기 직전 — 그 사이 pause가 끼어 거짓 Denied가 되지 않게).
namespace rocks::audio::miniaudio_support {

namespace {

constexpr char RecordAudioPermission[] = "android.permission.RECORD_AUDIO";
// PackageManager.PERMISSION_GRANTED·GET_PERMISSIONS다.
constexpr jint PermissionGranted = 0;
constexpr jint GetPermissionsFlag = 0x00001000;
// requestPermissions 요청 코드다(답을 받지 않으므로 표지일 뿐이다).
constexpr jint MicrophoneRequestCode = 0x524F;
// JNI 지역 참조 칸이다(한 호출에서 만드는 지역 참조 상한).
constexpr jint LocalFrameCapacity = 16;

platform::Atomic<uint32> mark{static_cast<uint32>(AndroidMicrophoneMark::None)};
// 요청 때의 pause 계수다(UI 스레드가 창을 띄우기 직전에 적는다 — 그 전에는 AndroidUnarmedPauses).
platform::Atomic<uint64> pausesAtRequest{AndroidUnarmedPauses};
// JNI 실패 Warning은 한 번만 남긴다(query는 자주 불린다).
platform::Atomic<uint32> jniFailureReported;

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

AndroidMicrophoneMark LoadMark() noexcept {
    return static_cast<AndroidMicrophoneMark>(mark.Load<platform::MemoryOrder::Acquire>());
}

void StoreMark(AndroidMicrophoneMark value) noexcept {
    mark.Store<platform::MemoryOrder::Release>(static_cast<uint32>(value));
}

void ReportJniFailureOnce(const char* what) noexcept {
    if (jniFailureReported.Exchange<platform::MemoryOrder::AcquireRelease>(1) == 0) {
        Log::Warning(LogMiniaudioCapture,
                     "Microphone permission check failed ({What}); the permission stays "
                     "undetermined",
                     what);
    }
}

// 지금 스레드의 JNIEnv다. 붙어 있지 않으면 붙이고 스레드가 끝날 때 뗀다(매 호출 붙였다 떼면 Java
// Thread 객체가 매번 생긴다). 지역 참조는 한 칸(PushLocalFrame)에 모아 소멸 때 놓는다.
class JniScope final {
public:
    explicit JniScope(ANativeActivity* activity) noexcept {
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

    ~JniScope() noexcept {
        if (env_ != nullptr) {
            (void)env_->PopLocalFrame(nullptr);
        }
    }

    JniScope(const JniScope&) = delete;
    JniScope& operator=(const JniScope&) = delete;

    JNIEnv* Env() const noexcept {
        return env_;
    }

private:
    JNIEnv* env_ = nullptr;
};

// JNI 호출 뒤 Java 예외가 있으면 지우고 false다.
bool NoException(JNIEnv* env) noexcept {
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }

    return true;
}

// checkSelfPermission 결과다.
enum class Granted : uint8 {
    No,
    Yes,
    Failed
};

// Context.checkSelfPermission(RECORD_AUDIO) == GRANTED다.
Granted HasRecordAudio(JNIEnv* env, jobject activity) noexcept {
    jclass activityClass = env->GetObjectClass(activity);
    jmethodID check =
        env->GetMethodID(activityClass, "checkSelfPermission", "(Ljava/lang/String;)I");
    if (!NoException(env) || check == nullptr) {
        return Granted::Failed;
    }

    jstring name = env->NewStringUTF(RecordAudioPermission);
    if (!NoException(env) || name == nullptr) {
        return Granted::Failed;
    }

    const jint result = env->CallIntMethod(activity, check, name);
    if (!NoException(env)) {
        return Granted::Failed;
    }

    return result == PermissionGranted ? Granted::Yes : Granted::No;
}

// manifest의 uses-permission에 RECORD_AUDIO가 있는지다
// (PackageManager.getPackageInfo(이름, GET_PERMISSIONS).requestedPermissions). 읽지 못하면 true다
// (판정 불가 — 창 요청으로 넘긴다).
bool DeclaresRecordAudio(JNIEnv* env, jobject activity) noexcept {
    jclass activityClass = env->GetObjectClass(activity);
    jmethodID getPackageManager = env->GetMethodID(activityClass, "getPackageManager",
                                                   "()Landroid/content/pm/PackageManager;");
    jmethodID getPackageName =
        env->GetMethodID(activityClass, "getPackageName", "()Ljava/lang/String;");
    if (!NoException(env) || getPackageManager == nullptr || getPackageName == nullptr) {
        return true;
    }

    jobject manager = env->CallObjectMethod(activity, getPackageManager);
    jobject packageName = env->CallObjectMethod(activity, getPackageName);
    if (!NoException(env) || manager == nullptr || packageName == nullptr) {
        return true;
    }

    jmethodID getPackageInfo =
        env->GetMethodID(env->GetObjectClass(manager), "getPackageInfo",
                         "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;");
    if (!NoException(env) || getPackageInfo == nullptr) {
        return true;
    }

    jobject info = env->CallObjectMethod(manager, getPackageInfo, packageName, GetPermissionsFlag);
    if (!NoException(env) || info == nullptr) {
        return true;
    }

    jfieldID requestedField =
        env->GetFieldID(env->GetObjectClass(info), "requestedPermissions", "[Ljava/lang/String;");
    if (!NoException(env) || requestedField == nullptr) {
        return true;
    }

    auto requested = static_cast<jobjectArray>(env->GetObjectField(info, requestedField));
    if (!NoException(env)) {
        return true;
    }

    if (requested == nullptr) {
        return false;
    }

    const jsize count = env->GetArrayLength(requested);
    for (jsize index = 0; index < count; ++index) {
        auto entry = static_cast<jstring>(env->GetObjectArrayElement(requested, index));
        if (!NoException(env) || entry == nullptr) {
            continue;
        }

        const char* chars = env->GetStringUTFChars(entry, nullptr);
        if (chars == nullptr) {
            (void)NoException(env);
            continue;
        }

        const bool same = strcmp(chars, RecordAudioPermission) == 0;
        env->ReleaseStringUTFChars(entry, chars);
        env->DeleteLocalRef(entry);
        if (same) {
            return true;
        }
    }

    return false;
}

// UI 스레드에서 창을 띄운다. 액티비티가 그 사이 pause됐으면 요청을 거둔다(백그라운드에서는 창이 안
// 뜨고 돌아올 때의 resume을 답으로 잘못 읽는다). 요청 때의 pause 계수는 여기서 적는다(수명 콜백과
// 같은 스레드라 일관된다). Activity.requestPermissions가 실패하면 Pending을 거두고 Warning이다.
void RequestOnUiThread(void*) noexcept {
    if (!launch::android::IsResumed()) {
        StoreMark(AndroidMicrophoneMark::None);
        Log::Warning(LogMiniaudioCapture,
                     "The microphone permission dialog was not shown: the activity paused before "
                     "it could open (request again in the foreground)");
        return;
    }

    pausesAtRequest.Store<platform::MemoryOrder::Release>(launch::android::PauseCount());
    ANativeActivity* activity = launch::android::CurrentActivity();
    JniScope scope(activity);
    JNIEnv* env = scope.Env();
    bool requested = false;
    if (env != nullptr) {
        jclass stringClass = env->FindClass("java/lang/String");
        jstring name = env->NewStringUTF(RecordAudioPermission);
        jmethodID request = env->GetMethodID(env->GetObjectClass(activity->clazz),
                                             "requestPermissions", "([Ljava/lang/String;I)V");
        if (NoException(env) && stringClass != nullptr && name != nullptr && request != nullptr) {
            jobjectArray names = env->NewObjectArray(1, stringClass, name);
            if (NoException(env) && names != nullptr) {
                env->CallVoidMethod(activity->clazz, request, names, MicrophoneRequestCode);
                requested = NoException(env);
            }
        }
    }

    if (!requested) {
        StoreMark(AndroidMicrophoneMark::None);
        Log::Warning(LogMiniaudioCapture,
                     "The microphone permission dialog could not be shown (requestPermissions "
                     "failed)");
    }
}

AudioCapturePermission QueryAndroidMicrophone(void*) noexcept {
    ANativeActivity* activity = launch::android::CurrentActivity();
    bool granted = false;
    if (activity != nullptr) {
        JniScope scope(activity);
        if (scope.Env() == nullptr) {
            ReportJniFailureOnce("no JNI environment on this thread");
        } else {
            const Granted result = HasRecordAudio(scope.Env(), activity->clazz);
            if (result == Granted::Failed) {
                ReportJniFailureOnce("checkSelfPermission failed");
            }

            granted = result == Granted::Yes;
        }
    }

    const AndroidMicrophoneMark current = LoadMark();
    const AudioCapturePermission decided = DecideAndroidMicrophone(
        granted, current, pausesAtRequest.Load<platform::MemoryOrder::Acquire>(),
        launch::android::PauseCount(), launch::android::IsResumed());
    if (decided == AudioCapturePermission::Granted && current != AndroidMicrophoneMark::None) {
        StoreMark(AndroidMicrophoneMark::None);
    } else if (decided == AudioCapturePermission::Denied &&
               current == AndroidMicrophoneMark::Pending) {
        StoreMark(AndroidMicrophoneMark::Denied);
    }

    return decided;
}

Result<void> RequestAndroidMicrophone(void* user) noexcept {
    const AudioCapturePermission current = QueryAndroidMicrophone(user);
    if (current == AudioCapturePermission::Granted || current == AudioCapturePermission::Pending) {
        return Result<void>::Success();
    }

    ANativeActivity* activity = launch::android::CurrentActivity();
    if (activity == nullptr) {
        Log::Warning(LogMiniaudioCapture,
                     "Microphone permission was not requested: no Android activity (not an APK)");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!launch::android::IsResumed()) {
        Log::Warning(LogMiniaudioCapture,
                     "Microphone permission was not requested: the activity is not resumed "
                     "(request it while the app is in the foreground)");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    {
        JniScope scope(activity);
        if (scope.Env() != nullptr && !DeclaresRecordAudio(scope.Env(), activity->clazz)) {
            StoreMark(AndroidMicrophoneMark::Denied);
            Log::Warning(LogMiniaudioCapture, "RECORD_AUDIO is not declared in the manifest; set "
                                              "AndroidPackage.Microphone");
            return Result<void>::Success();
        }
    }

    pausesAtRequest.Store<platform::MemoryOrder::Release>(AndroidUnarmedPauses);
    StoreMark(AndroidMicrophoneMark::Pending);
    if (!launch::android::PostToUiThread(&RequestOnUiThread, nullptr)) {
        StoreMark(AndroidMicrophoneMark::None);
        Log::Warning(LogMiniaudioCapture,
                     "Microphone permission was not requested: the UI thread is not reachable");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

} // namespace

AudioCapturePermissionApi PlatformCapturePermission() noexcept {
    AudioCapturePermissionApi api;
    api.query = &QueryAndroidMicrophone;
    api.request = &RequestAndroidMicrophone;
    api.runtimePrompt = true;
    return api;
}

void NoteCaptureOpenResult(ErrorCode result) noexcept {
    (void)result;
}

} // namespace rocks::audio::miniaudio_support
