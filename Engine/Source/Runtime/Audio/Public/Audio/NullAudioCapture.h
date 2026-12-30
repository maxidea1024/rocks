#pragma once

#include <Audio/AudioCapture.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>

// 장치 없는 capture 시험 backend와 권한 흉내다(Docs/Design/AudioSystem 3.57.45.5절). 스레드가
// 없다 — Push를 부른 스레드가 capture 스레드 노릇을 한다.
//
// 사용 예(시험):
//   NullAudioCapturePermission permission;
//   permission.SetState(AudioCapturePermission::Granted);
//   NullAudioCaptureHost host(permission);
//   AudioCaptureBackendRegistry registry;
//   host.Register(registry);
//   auto stream = AudioCaptureStream::TryOpen(request,
//   registry.Factory().Create(allocator).Value(),
//                                             registry.Permission(), {}, allocator);
//   host.LastBackend()->Push(samples, frames);     // 콜백 한 번
namespace rocks::audio {

// 협상 기본값이다(요청이 0일 때).
inline constexpr uint32 NullCaptureDefaultSampleRate = 48000;
inline constexpr uint32 NullCaptureDefaultCallbackFrames = 480;

class ROCKS_AUDIO_API NullAudioCapture final : public AudioCaptureBackend {
public:
    NullAudioCapture() noexcept = default;
    ~NullAudioCapture() noexcept override;

    NullAudioCapture(const NullAudioCapture&) = delete;
    NullAudioCapture& operator=(const NullAudioCapture&) = delete;

    // 협상: rate는 요청값(0이면 NullCaptureDefaultSampleRate), 채널은 요청값, 주기는 요청값(0이면
    // NullCaptureDefaultCallbackFrames)이다. FailOpen으로 정한 오류가 있으면 그것이다.
    Result<AudioCaptureFormat> Open(const AudioCaptureRequest& request,
                                    AudioCaptureCallback& callback) noexcept override;
    Result<void> Start() noexcept override;
    Result<void> Stop() noexcept override;
    void Close() noexcept override;
    // 장치 하나("Null Capture", 기본)다.
    Result<uint32> EnumerateDevices(Span<AudioDeviceInfo> out) noexcept override;
    const char* Name() const noexcept override;
    int32 LastNativeError() const noexcept override;
    uint32 PollDeviceEvents() noexcept override;

    // 다음 Open이 error로 실패한다(None이면 지운다).
    void FailOpen(ErrorCode error) noexcept {
        failOpen_ = error;
    }

    // 다음 PollDeviceEvents가 AudioDeviceEventLost를 돌려준다.
    void SignalLost() noexcept;

    // interleaved(frames × 협상 채널) PCM을 콜백에 넘긴다. Start 뒤·Stop 전에만 넘기고 넘겼으면
    // 참이다. 콜백 장벽이 없으므로 Push와 Start·Stop·Close는 같은 스레드에서 부른다(다른 스레드에서
    // Push하면 "Stop 뒤 콜백 없음"이 보장되지 않는다).
    bool Push(const float* interleaved, uint32 frames) noexcept;

    bool IsStarted() const noexcept {
        return started_;
    }

    const AudioCaptureFormat& Format() const noexcept {
        return format_;
    }

private:
    AudioCaptureCallback* callback_ = nullptr;
    AudioCaptureFormat format_;
    ErrorCode failOpen_ = ErrorCode::None;
    bool started_ = false;
    platform::Atomic<uint32> events_;
};

// 권한 흉내다. Api()의 user에 자신을 넣는다. 객체는 그 Api를 쓰는 동안 살아 있어야 한다.
// - Request는 Pending이면 아무것도 하지 않는다. runtimePrompt가 참이면 Pending으로 두고(Resolve가
//   끝낸다), 거짓이면(Windows 흉내) 상태를 바꾸지 않는다.
// - RequestError로 정한 오류가 있으면 Request가 그것으로 실패한다.
class ROCKS_AUDIO_API NullAudioCapturePermission final {
public:
    NullAudioCapturePermission() noexcept = default;

    NullAudioCapturePermission(const NullAudioCapturePermission&) = delete;
    NullAudioCapturePermission& operator=(const NullAudioCapturePermission&) = delete;

    void SetState(AudioCapturePermission state) noexcept;
    AudioCapturePermission State() const noexcept;

    void SetRuntimePrompt(bool prompt) noexcept {
        runtimePrompt_ = prompt;
    }

    void SetRequestError(ErrorCode error) noexcept {
        requestError_ = error;
    }

    // Pending을 끝낸다(허용 Granted, 아니면 Denied). Pending이 아니면 아무것도 하지 않는다.
    void Resolve(bool granted) noexcept;

    // Request가 불린 수다.
    uint32 Requests() const noexcept {
        return requests_.Load<platform::MemoryOrder::Relaxed>();
    }

    AudioCapturePermissionApi Api() noexcept;

private:
    static AudioCapturePermission QueryThunk(void* user) noexcept;
    static Result<void> RequestThunk(void* user) noexcept;

    platform::Atomic<uint32> state_;
    platform::Atomic<uint32> requests_;
    ErrorCode requestError_ = ErrorCode::None;
    bool runtimePrompt_ = true;
};

// registry에 Null backend factory와 권한 흉내를 넣는 시험 호스트다. 만든 backend 가운데 마지막
// 것을 기억한다(시험이 Push한다). 그 포인터는 backend를 가진 stream이 Shutdown하거나 파괴되기
// 전까지만 유효하다(stream이 backend를 놓는다).
class ROCKS_AUDIO_API NullAudioCaptureHost final {
public:
    explicit NullAudioCaptureHost(NullAudioCapturePermission& permission) noexcept
        : permission_(permission) {
    }

    NullAudioCaptureHost(const NullAudioCaptureHost&) = delete;
    NullAudioCaptureHost& operator=(const NullAudioCaptureHost&) = delete;

    void Register(AudioCaptureBackendRegistry& registry) noexcept;

    // 다음에 만드는 backend의 Open이 error로 실패한다.
    void FailNextOpen(ErrorCode error) noexcept {
        failNextOpen_ = error;
    }

    NullAudioCapture* LastBackend() const noexcept {
        return last_;
    }

    uint32 Created() const noexcept {
        return created_;
    }

private:
    static Result<UniquePtr<AudioCaptureBackend>> CreateThunk(void* user,
                                                              Allocator& allocator) noexcept;

    NullAudioCapturePermission& permission_;
    NullAudioCapture* last_ = nullptr;
    ErrorCode failNextOpen_ = ErrorCode::None;
    uint32 created_ = 0;
};

} // namespace rocks::audio
