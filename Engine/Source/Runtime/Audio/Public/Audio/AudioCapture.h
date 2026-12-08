#pragma once

#include <Audio/AudioOutput.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>

// 마이크 입력 backend 계약이다(Docs/Design/AudioSystem 3.57.45절 — UE Audio::IAudioCaptureStream·
// IAudioCaptureFactory 대응). 출력 backend(AudioOutput.h)와 같은 모양이다. backend는 장치를 열고
// capture 스레드에서 콜백으로 PCM을 넘긴다. 링·지연 조절·재생은 AudioCaptureStream이 한다.
// 권한은 프로세스 전역이라 backend 객체가 아니라 registry의 권한 API에 둔다.
//
// 사용 예(호스트 — backend 모듈 lease가 registry를 채운다):
//   AudioCaptureBackendRegistry registry;
//   (void)modules.Services().Register(registry);
//   (void)modules.StartEngineGroup();      // AudioMiniaudio가 factory·권한 API를 넣는다
//   const AudioCapturePermissionApi permission = registry.Permission();
//   if (permission.IsValid() && permission.Query() == AudioCapturePermission::NotDetermined) {
//       (void)permission.Request();        // 권한 창(Android·Apple) — 답은 뒤에 Query로 본다
//   }
namespace rocks::audio {

// 요청 채널 기본값이다(음성 — 모노).
inline constexpr uint32 DefaultCaptureChannels = 1;

// capture 요청이다. 채널 변환은 backend가 한다(장치 채널 → 요청 채널).
struct AudioCaptureRequest {
    // 0이면 장치 기본 rate다. 아니면 [MinClipSampleRate, MaxClipSampleRate].
    uint32 sampleRate = 0;
    // 1·2·4·6·8(생성기 채널 규칙 — 3.57.15절).
    uint32 channels = DefaultCaptureChannels;
    // 콜백 주기다(0이면 backend 기본).
    uint32 callbackFrames = 0;
    // 비면 기본 장치다(EnumerateDevices의 id).
    AudioDeviceId device;
    // 플랫폼 음성 처리(에코 제거 등) 입력 경로를 쓴다(UE bUseHardwareAEC). 없는 플랫폼은 무시한다.
    bool voiceProcessing = false;
};

// 협상된 형식이다.
struct AudioCaptureFormat {
    uint32 sampleRate = 0;
    uint32 channels = 0;
    // 협상 주기다(실제 콜백 크기의 추정치 — 더 크게 올 수 있다, 0은 모름).
    uint32 callbackFrames = 0;
};

// 콜백이 받는 PCM 보기다(Float32 interleaved — frames × channels 표본).
struct AudioCaptureView {
    const float* data = nullptr;
    uint32 frames = 0;
    uint32 channels = 0;
};

// capture PCM을 받는 곳이다. backend capture 스레드(AudioRT 아님)에서 Start와 Stop 사이에만
// 불린다. 무할당·무잠금이어야 한다.
class AudioCaptureCallback {
public:
    virtual void Captured(const AudioCaptureView& view) noexcept = 0;

protected:
    ~AudioCaptureCallback() = default;
};

// 장치 입력 backend다. 한 객체는 장치 하나를 연다. 함수는 제어 쪽 한 스레드에서 부른다(콜백 제외).
class ROCKS_AUDIO_API AudioCaptureBackend {
public:
    virtual ~AudioCaptureBackend() = default;

    // 장치를 연다(아직 콜백 없음). callback은 Close까지 살아 있어야 한다. 오류: 장치 없음 NotFound,
    // 장치 점유 Busy, OS 접근 거부 PermissionDenied, 할당 실패 OutOfMemory, 그 밖 Unsupported
    // (native 오류는 LastNativeError), iOS(모바일 세션 전) UnsupportedCapability.
    virtual Result<AudioCaptureFormat> Open(const AudioCaptureRequest& request,
                                            AudioCaptureCallback& callback) noexcept = 0;
    virtual Result<void> Start() noexcept = 0;
    // 돌아오면 콜백이 없다.
    virtual Result<void> Stop() noexcept = 0;
    // Stop을 포함한다. 여러 번 불러도 된다.
    virtual void Close() noexcept = 0;
    // 입력 장치 목록을 out에 채우고 전체 수를 돌려준다(out이 작으면 앞부분만).
    virtual Result<uint32> EnumerateDevices(Span<AudioDeviceInfo> out) noexcept = 0;
    virtual const char* Name() const noexcept = 0;
    virtual int32 LastNativeError() const noexcept = 0;

    // 마지막 호출 뒤 생긴 장치 사건 표지(AudioDeviceEventLost 등)를 돌려주고 지운다(제어 쪽).
    virtual uint32 PollDeviceEvents() noexcept {
        return 0;
    }
};

// 마이크 권한 상태다(3.57.45.2절).
// - NotDetermined: 아직 묻지 않았다. Request가 Pending으로 바꾼다.
// - Pending: 답(권한 창)을 기다린다.
// - Granted: 허용됐다.
// - Denied: 거부됐다(부모 통제·MDM 제한 포함). Request를 다시 부르면 Pending이다.
enum class AudioCapturePermission : uint8 {
    NotDetermined,
    Pending,
    Granted,
    Denied
};

// 진단용 이름이다(예: Pending → "Pending"). 모르는 값은 "Unknown"이다.
ROCKS_AUDIO_API const char* AudioCapturePermissionName(AudioCapturePermission permission) noexcept;

// 플랫폼 권한 함수다. query·request는 어느 스레드에서든 부를 수 있고 막지 않는다. user는 함수에
// 그대로 넘긴다(Null 시험 backend가 자기 객체를 넣는다).
struct AudioCapturePermissionApi {
    void* user = nullptr;
    AudioCapturePermission (*query)(void* user) noexcept = nullptr;
    // 권한 창을 띄우라고 요청한다. Pending이면 아무것도 하지 않고 성공이다. 오류는 플랫폼마다
    // 다르다(Android 액티비티가 resumed가 아님 NotReady 등).
    Result<void> (*request)(void* user) noexcept = nullptr;
    // 플랫폼에 런타임 권한 창이 있는가(Android·Apple 참, Windows 거짓). 참이면 stream 열기가
    // backend를 열기 전에 상태를 판정한다.
    bool runtimePrompt = false;

    bool IsValid() const noexcept {
        return query != nullptr && request != nullptr;
    }

    AudioCapturePermission Query() const noexcept {
        return query(user);
    }

    Result<void> Request() const noexcept {
        return request(user);
    }
};

// backend를 만드는 함수다. user는 그대로 넘긴다.
struct AudioCaptureBackendFactory {
    void* user = nullptr;
    Result<UniquePtr<AudioCaptureBackend>> (*create)(void* user,
                                                     Allocator& allocator) noexcept = nullptr;

    explicit operator bool() const noexcept {
        return create != nullptr;
    }

    Result<UniquePtr<AudioCaptureBackend>> Create(Allocator& allocator) const noexcept {
        return create(user, allocator);
    }
};

// 호스트가 소유하고 HostServices에 등록하는 capture backend 자리다. backend 모듈 lease가 Startup에
// factory·권한 API를 넣고 Shutdown에 뺀다. 엔진(AudioEngineSubsystem)이 읽는다. 쓰기와 읽기는
// 모듈 시작·종료와 엔진 수명으로 순서가 정해진다(잠금 없음 — 출력 registry와 같다).
class AudioCaptureBackendRegistry final {
public:
    void SetFactory(AudioCaptureBackendFactory factory) noexcept {
        factory_ = factory;
    }

    AudioCaptureBackendFactory Factory() const noexcept {
        return factory_;
    }

    void SetPermission(AudioCapturePermissionApi permission) noexcept {
        permission_ = permission;
    }

    AudioCapturePermissionApi Permission() const noexcept {
        return permission_;
    }

private:
    AudioCaptureBackendFactory factory_;
    AudioCapturePermissionApi permission_;
};

} // namespace rocks::audio

ROCKS_DECLARE_HOST_SERVICE(rocks::audio::AudioCaptureBackendRegistry, ROCKS_AUDIO_API)
