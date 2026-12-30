#pragma once

#include <Audio/AudioCapture.h>
#include <Audio/AudioGenerator.h>
#include <Audio/AudioSignalPatchRing.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>

// 열린 마이크 입력 하나다(Docs/Design/AudioSystem 3.57.45.3절 — UE FAudioCapture·
// FAudioCaptureSynth 대응). backend 콜백(capture 스레드)이 PCM을 SPSC 링에 쓰고, 소비자 하나(생성기
// 또는 reader)가 읽는다. 생성기는 jitter만큼 모은 뒤 읽기 시작하고, capture·출력 장치 시계 차이로
// 쌓인 지연을 버린다(drift).
//
// 사용 예(엔진 밖에서 직접 — 보통은 AudioEngineSubsystem::OpenCapture):
//   auto stream = AudioCaptureStream::TryOpen(request, Move(backend), registry.Permission(), {},
//                                             allocator);
//   auto generator = stream.Value()->CreateGenerator(allocator);  // 믹서 생성기 칸에 등록
//   ...
//   stream.Value()->Shutdown();   // backend 모듈이 내려가기 전에
//
// 앱이 뒤로 갈 때 엔진은 OpenCapture로 연 stream만 멈춘다. 직접 연 stream은 연 쪽이
// SetSuspended를 부른다(EngineSubsystem::OnAppLifecycleEvent).
//
// 스레드: TryOpen·Start·Stop·Shutdown·Update·CreateGenerator·AcquireReader는 제어 쪽 한 스레드,
// 생성기는 AudioRT, reader는 그것을 가진 스레드 하나, 계수·State·Stats는 어느 스레드든 읽는다.
namespace rocks::audio {

// 링 길이 기본값과 범위다(ms).
inline constexpr uint32 CaptureRingMilliseconds = 200;
inline constexpr uint32 MinCaptureRingMilliseconds = 20;
inline constexpr uint32 MaxCaptureRingMilliseconds = 2000;
// 생성기가 읽기 시작하기 전에 모으는 frame 수 기본값과 상한이다(UE FAudioCaptureSynth가 1024
// 표본 넘게 모이면 읽기 시작하는 값).
inline constexpr uint32 DefaultCaptureJitterFrames = 1024;
inline constexpr uint32 MaxCaptureJitterFrames = 65536;
// 콜백 PCM을 이 frame 수 조각으로 나눠 링에 쓴다(비유한 표본 정리용 scratch 크기).
inline constexpr uint32 CaptureChunkFrames = 1024;

struct AudioCaptureOptions {
    // 링 길이다. [MinCaptureRingMilliseconds, MaxCaptureRingMilliseconds].
    uint32 ringMilliseconds = CaptureRingMilliseconds;
    // 생성기 jitter다. [0, MaxCaptureJitterFrames].
    uint32 jitterFrames = DefaultCaptureJitterFrames;
};

// stream 상태다. Closed는 끝 상태다.
enum class AudioCaptureState : uint8 {
    Running,
    // Stop 뒤(Start로 다시).
    Stopped,
    // 장치가 사라졌다(게임이 닫고 다시 연다).
    Lost,
    // Shutdown 뒤(backend를 놓았다).
    Closed
};

// 진단용 이름이다(예: Lost → "Lost"). 모르는 값은 "Unknown"이다.
ROCKS_AUDIO_API const char* AudioCaptureStateName(AudioCaptureState state) noexcept;

// 계수(relaxed — 진단)다. frame 단위다.
struct AudioCaptureStats {
    // 콜백으로 받은 frame 누계다.
    uint64 capturedFrames = 0;
    // 소비자가 있는데 링 자리가 모자라 버린 frame이다.
    uint64 overrunFrames = 0;
    // 소비자가 없어 버린 frame이다(정상).
    uint64 idleDroppedFrames = 0;
    // 생성기가 모자라 0으로 채운 frame이다.
    uint64 underrunFrames = 0;
    // 생성기가 쌓인 지연을 줄이려고 버린 frame이다.
    uint64 driftDiscardFrames = 0;
    // 0으로 바꾼 비유한 표본 수다.
    uint64 nonFiniteSamples = 0;
    // 지금 링에 있는 frame 수다.
    uint32 bufferedFrames = 0;
    // 관측한 가장 큰 콜백 frame 수다.
    uint32 maxCallbackFrames = 0;
};

class AudioCaptureReader;

class ROCKS_AUDIO_API AudioCaptureStream final : public EnableSharedFromThis<AudioCaptureStream>,
                                                 private AudioCaptureCallback {
    // 생성자를 TryOpen·AcquireReader만 부르게 하는 표지다(밖에서는 이름을 쓸 수 없다).
    struct ConstructKey {
        explicit ConstructKey() noexcept = default;
    };

public:
    // backend를 열고 링을 만들어 Start한다(3.57.45.3절).
    // - permission.runtimePrompt가 참이면 먼저 상태를 본다: NotDetermined·Pending은 NotReady,
    //   Denied는 PermissionDenied다(둘 다 Warning — backend를 열지 않는다).
    // - 요청: channels 1·2·4·6·8, sampleRate 0 또는 clip rate 범위, options 범위 — 밖은
    //   InvalidArgument. backend null도 InvalidArgument.
    // - backend Open 오류는 그대로 올린다(PermissionDenied는 Warning). 협상 형식의 채널이 요청과
    //   다르거나 rate가 clip rate 범위 밖이면 Unsupported·Warning이다.
    // allocator는 stream보다 오래 살아야 한다.
    [[nodiscard]] static Result<SharedPtr<AudioCaptureStream>>
    TryOpen(const AudioCaptureRequest& request, UniquePtr<AudioCaptureBackend> backend,
            const AudioCapturePermissionApi& permission, const AudioCaptureOptions& options,
            Allocator& allocator) noexcept;

    // TryOpen 전용이다(SharedPtr::TryMake가 부른다).
    AudioCaptureStream(ConstructKey key, Allocator& allocator) noexcept;
    ~AudioCaptureStream() noexcept;

    AudioCaptureStream(const AudioCaptureStream&) = delete;
    AudioCaptureStream& operator=(const AudioCaptureStream&) = delete;

    const AudioCaptureFormat& Format() const noexcept {
        return format_;
    }

    // backend 이름이다(Shutdown 뒤에도 남는다).
    const char* BackendName() const noexcept {
        return backendName_;
    }

    uint32 JitterFrames() const noexcept {
        return jitter_;
    }

    uint32 CapacityFrames() const noexcept {
        return capacity_;
    }

    AudioCaptureState State() const noexcept {
        return static_cast<AudioCaptureState>(state_.Load<platform::MemoryOrder::Acquire>());
    }

    AudioCaptureStats Stats() const noexcept;

    // 멈춘 stream을 다시 시작한다(Stopped에서만 — 아니면 InvalidArgument, backend 오류는 그대로).
    Result<void> Start() noexcept;
    // 멈춘다(Running에서만 — 아니면 InvalidArgument). 돌아오면 콜백이 없다.
    Result<void> Stop() noexcept;
    // 앱이 뒤로 간 동안 장치만 멈춘다(3.62.5절 — 엔진이 부른다). State는 게임이 정한 대로다: 멈춘
    // 동안의 Start와 Stop은 상태만 바꾸고, 풀 때 Running이면 장치를 다시 시작한다. 다시 시작하지
    // 못하면 Stopped와 Warning이다.
    void SetSuspended(bool suspended) noexcept;
    // backend를 닫고 놓는다(Closed). 여러 번 불러도 된다. 그 뒤 소비자는 0을 낸다. backend 모듈이
    // 내려가기 전에 불러야 한다(소멸도 같은 일을 한다).
    void Shutdown() noexcept;
    // 장치 사건을 본다(제어 쪽 — 엔진은 묶음마다). 장치가 사라졌으면 Lost와 Warning 한 번이다. 받은
    // 사건 표지를 돌려준다.
    uint32 Update() noexcept;

    // 이 stream을 읽는 생성기를 만든다(제어 쪽 — 할당). 채널·rate는 stream과 같고 끝을 모른다
    // (NoGeneratorEndFrame). 오류: 소비자가 이미 있음 Busy, Closed면 InvalidArgument, 할당 실패.
    Result<UniquePtr<AudioGenerator>> CreateGenerator(Allocator& allocator) noexcept;
    // 게임 스레드에서 당겨 읽는 reader를 만든다. 오류는 CreateGenerator와 같다.
    Result<UniquePtr<AudioCaptureReader>> AcquireReader(Allocator& allocator) noexcept;

    // 생성기 drift 버림 문턱의 여유다(3.57.45.4절): min(max(jitter, 관측 최대 콜백 frame),
    // 용량 − jitter − MaxBlockFrames − CaptureChunkFrames).
    uint32 SlackFrames() const noexcept;

private:
    class Generator;
    friend class AudioCaptureReader;

    enum class Consumer : uint32 {
        None,
        Generator,
        Reader
    };

    void Captured(const AudioCaptureView& view) noexcept override;
    bool TryAcquireConsumer(Consumer kind) noexcept;
    void ReleaseConsumer() noexcept;
    void SetState(AudioCaptureState state) noexcept;
    Result<void> StartBackend() noexcept;
    Result<void> StopBackend() noexcept;

    UniquePtr<AudioCaptureBackend> backend_;
    UniquePtr<AudioSignalPatchRing> ring_;
    Array<float> scratch_;
    AudioCaptureFormat format_;
    char backendName_[32] = {};
    uint32 jitter_ = 0;
    uint32 capacity_ = 0;
    bool lostWarned_ = false;
    bool suspended_ = false;
    platform::Atomic<uint32> state_{static_cast<uint32>(AudioCaptureState::Closed)};
    platform::Atomic<uint32> consumer_{static_cast<uint32>(Consumer::None)};
    platform::Atomic<uint32> maxCallbackFrames_;
    platform::Atomic<uint64> capturedFrames_;
    platform::Atomic<uint64> overrunFrames_;
    platform::Atomic<uint64> idleDroppedFrames_;
    platform::Atomic<uint64> underrunFrames_;
    platform::Atomic<uint64> driftDiscardFrames_;
    platform::Atomic<uint64> nonFiniteSamples_;
};

// 게임 스레드가 당겨 읽는 소비자다(3.57.45.4절 — UE UAudioCapture). 자리 조절(jitter·drift)은
// 하지 않는다. 만들 때 링에 남은 묵은 PCM을 버린다. 놓으면 다른 소비자를 만들 수 있다.
//
// 스레드: 만든 뒤에는 한 스레드만 부른다.
class ROCKS_AUDIO_API AudioCaptureReader {
public:
    // AcquireReader 전용이다.
    AudioCaptureReader(AudioCaptureStream::ConstructKey key,
                       SharedPtr<AudioCaptureStream> stream) noexcept;
    ~AudioCaptureReader() noexcept;

    AudioCaptureReader(const AudioCaptureReader&) = delete;
    AudioCaptureReader& operator=(const AudioCaptureReader&) = delete;

    uint32 Channels() const noexcept {
        return stream_->Format().channels;
    }

    uint32 SampleRate() const noexcept {
        return stream_->Format().sampleRate;
    }

    // 읽을 수 있는 frame 수다(Closed면 0).
    uint32 AvailableFrames() const noexcept;

    // 최대 out.frameCount frame을 out(채널 수 ≤ 링이면 앞 채널만, 많으면 남는 채널은 0)에 읽는다.
    // 읽은 frame 수다(out의 그 뒤는 건드리지 않는다). Closed면 0이다.
    uint32 Read(const PlanarView& out) noexcept;

private:
    SharedPtr<AudioCaptureStream> stream_;
};

} // namespace rocks::audio
