#pragma once

#include <Audio/AudioMixer.h>
#include <Audio/AudioMixerTypes.h>
#include <Audio/AudioOutput.h>
#include <Audio/AudioOutputRing.h>
#include <Audio/AudioRenderThread.h>
#include <Audio/NullAudioOutput.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

namespace rocks::audio {

// AudioRT를 어떻게 돌릴지다.
enum class AudioRenderMode : uint8 {
    // 전용 AudioRT 스레드(실장치·타이머 Null).
    Thread,
    // 스레드 없이 호출자가 RenderAvailable을 부른다(시험 — Null은 수동 Pump와 함께 쓴다).
    Manual
};

// 장치 열기 옵션이다.
struct AudioOutputDeviceOptions {
    AudioRenderMode renderMode = AudioRenderMode::Thread;
    // backend가 없거나 실패해 Null로 갈 때의 방식이다.
    NullAudioOutputMode nullMode = NullAudioOutputMode::Timer;
    // 출력 링 칸 수 요청값이다(0이면 계산값, 3.2절 audio.mixer.buffercount).
    uint32 requestedBufferCount = 0;
    // AudioRT 명령 링 칸 수다(2의 거듭제곱, 기본 AudioRtCommandCapacity). 시험이 링 포화를 재현할
    // 때만 줄인다.
    uint32 commandCapacity = AudioRtCommandCapacity;
    // Null이 장치 기본 채널 요청에 돌려줄 장치 칸 수·위치다(시험 — 3.50.3절, 0이면 요청 레이아웃).
    uint32 nullDeviceChannels = 0;
    AudioChannel nullDevicePositions[MaxDeviceChannels] = {};
};

// 장치 교체 사유다(3.50.8절).
enum class AudioDeviceSwapReason : uint8 {
    None,
    // 게임·콘솔 요청(UE SwapAudioOutputDevice).
    Requested,
    // 열린 장치를 잃었다.
    DeviceLost,
    // 기본 재생 장치가 바뀌었다.
    DefaultChanged,
    // 플랫폼 reroute(AAudio).
    Rerouted,
    // 콜백이 멈췄다(UE au.OverrunTimeoutMSec).
    Stalled,
    // Null로 간 뒤 실 장치를 다시 열어 본다.
    Retry,
    // 멈춘 장치가 다시 시작되지 않았다(Resume).
    Resumed
};

// 장치 교체 진행 상태다(AudioOutputDevice::PollSwap).
enum class AudioDeviceSwapStatus : uint8 {
    Idle,
    InProgress,
    // 끝났다(실 장치로 열었다). 멈춘 장치를 그대로 다시 시작했을 때도 이것이다(Null로 돌던
    // 장치면 Info().usingNull이 그대로 참이다).
    Succeeded,
    // 끝났지만 실 장치를 열지 못해 Null로 갔다.
    FellBackToNull
};

// 장치 교체 사유의 이름이다(로그).
ROCKS_AUDIO_API const char* AudioDeviceSwapReasonName(AudioDeviceSwapReason reason) noexcept;

// 열린 장치 정보다(로그·진단).
struct AudioOutputDeviceInfo {
    AudioOutputFormat format;
    // 열어 달라고 한 장치다(비면 그때의 기본 장치).
    AudioDeviceId device;
    // 실제로 연 장치의 이름이다(UTF-8). Null이거나 backend가 이름을 모르면 비어 있다.
    char deviceName[MaxAudioDeviceNameBytes + 1] = {};
    uint32 bufferCount = 0;
    // 실제 쓰는 backend 이름이다(Null이면 "Null").
    const char* backendName = nullptr;
    // backend가 없거나 실패해 Null로 열었는지다(장치 상태 Unavailable — 3.7.3절).
    bool usingNull = false;
    // 실 backend가 실패했을 때의 오류와 원래 OS·라이브러리 코드다(실패가 없으면 None·0).
    ErrorCode backendError = ErrorCode::None;
    int32 backendNativeError = 0;
    // AudioRT에 실제로 적용된 우선순위다(스레드 방식에서 조회했을 때만).
    bool priorityKnown = false;
    platform::ThreadPriority priority = platform::ThreadPriority::Normal;
    // 장치 교체(3.50.8절): 끝난 교체 수·실 장치를 열지 못한 수, 마지막 사유와 걸린 ns, 장치 위치로
    // 고른 장치 레이아웃(믹서 레이아웃과 다르면 콜백이 AC-3 이득 행렬로 바꾼다).
    uint32 swaps = 0;
    uint32 swapFailures = 0;
    AudioDeviceSwapReason lastSwapReason = AudioDeviceSwapReason::None;
    uint64 lastSwapNanoseconds = 0;
    ChannelLayout deviceLayout = ChannelLayout::Stereo;
};

// 출력 장치 하나다(Docs/Design/AudioSystem 3.33.4절): backend(없으면 Null) + 믹서 + 출력 링 +
// AudioRT.
//
// 열기: backend Open → 협상 rate로 믹서 생성(장치가 rate를 정한다) → 출력 링·AudioRT → 링을 채운 뒤
// backend Start. backend가 없거나 Open·Start가 실패하면 Null로
// 연다(원래 오류는 Info에 남긴다). 닫기: backend Stop(콜백 종료 장벽) → AudioRT 정지 → backend
// Close.
//
// 스레드 계약: Mixer()의 제어 쪽 메서드와 Submit은 제어 쪽 한 스레드에서 부른다. 객체는 옮기지
// 않는다 (콜백이 주소를 쥔다).
//
// 사용 예:
//   auto device = AudioOutputDevice::TryOpen(mixerConfig, Move(backend), request, {}, allocator);
//   AudioMixer& mixer = device.Value()->Mixer();
//   auto voice = mixer.AcquireVoice();
//   (void)device.Value()->Submit(mixer.PreparePlay(voice.Value(), clip, 0, false, {}).Value());
class ROCKS_AUDIO_API AudioOutputDevice {
public:
    // backend는 nullptr이어도 된다(Null로 연다). request.callbackFrames가 0이면 믹서 블록 frame
    // 수를 쓴다. 실패: 믹서 설정 오류는 InvalidArgument, 할당 실패는 OutOfMemory, Null조차 시작하지
    // 못하면 Unsupported.
    [[nodiscard]] static Result<UniquePtr<AudioOutputDevice>>
    TryOpen(const AudioMixerConfig& mixerConfig, UniquePtr<AudioOutputBackend> backend,
            const AudioOutputRequest& request, const AudioOutputDeviceOptions& options,
            Allocator& allocator) noexcept;

    explicit AudioOutputDevice(Allocator& allocator,
                               const AudioOutputDeviceOptions& options) noexcept;
    ~AudioOutputDevice() noexcept;
    AudioOutputDevice(const AudioOutputDevice&) = delete;
    AudioOutputDevice& operator=(const AudioOutputDevice&) = delete;

    // 장치를 닫는다. 두 번 불러도 된다. 믹서는 렌더만 멈추고 이 객체가 사라질 때까지 산다 — 제어
    // 쪽이 닫은 뒤에 잡은 칸과 생성기를 놓는다.
    void Close() noexcept;

    // 믹서다. 제어 쪽 메서드만 부른다(렌더 쪽은 AudioRT가 쓴다).
    AudioMixer& Mixer() noexcept {
        return *mixer_;
    }

    // 제어 쪽: 명령 하나를 AudioRT에 넣는다. 링이 차면 Busy다.
    Result<void> Submit(const AudioRtCommand& command) noexcept {
        return render_.Submit(command);
    }

    const AudioOutputDeviceInfo& Info() const noexcept {
        return info_;
    }

    AudioRenderCounters RenderCountersSnapshot() const noexcept {
        return render_.CountersSnapshot();
    }

    AudioOutputRingCounters RingCountersSnapshot() const noexcept {
        return ring_.CountersSnapshot();
    }

    // AudioRT 렌더 시간·깨움 지연 계측이다(3.50.10절 — 장치 열기에서 0, 교체 뒤에도 이어진다).
    AudioRenderTiming RenderTimingSnapshot() const noexcept {
        return render_.TimingSnapshot();
    }

    // 수동 방식: AudioRT 한 바퀴(명령을 넣고 링 빈 칸을 채운다)를 이 스레드에서 돈다.
    void RenderAvailable() noexcept;

    // Null로 열었을 때의 Null backend다(수동 Pump용). 실 backend면 nullptr이다.
    NullAudioOutput* NullOutput() noexcept {
        return info_.usingNull ? &null_ : nullptr;
    }

    // 출력 링이다(진단·시험).
    const AudioOutputRing& Ring() const noexcept {
        return ring_;
    }

    // --- 장치 교체(3.50.8절 — 장치를 연 스레드 하나에서 부른다) ---
    //
    // RequestSwap: 믹서·AudioRT를 그대로 두고 backend만 바꾸는 교체를 시작한다(device가 비면 기본
    // 장치). 스레드 방식 렌더는 장치 작업 스레드가 옛 backend Stop·Close → 새 backend Open·Start를
    // 하므로 부른 스레드는 막히지 않는다. 수동 렌더는 이 호출 안에서 끝낸다(시험 결정성). 새 장치는
    // 믹서 rate와 장치 기본 채널로 열고, 장치 레이아웃이 믹서와 다르면 AC-3 이득 행렬로 바꾼다. 링
    // 칸 수가 달라지면 AudioRT를 멈춘 사이에 링을 다시 만든다. 실 장치를 열지 못하면 Null로 간다
    // (Warning). 오류: 교체 중 Busy, 실 backend 없음(Null로만 연 장치) NotReady, 장치 작업 스레드를
    // 만들지 못함 Unsupported.
    // PollSwap: 진행 상태다. 끝난 교체는 한 번 Succeeded·FellBackToNull을 돌려주고 Info를 갱신한 뒤
    // Idle이다.
    // PollDeviceEvents: 실 backend가 돌 때 그 장치 이벤트(AudioDeviceEvent* bit)다(교체 중·Null은
    // 0). CheckStall: 실 backend가 스레드 렌더로 돌고 있는데 출력 링 소비 frame이 stallNanoseconds
    // 동안 늘지 않고 그 뒤 확인에서도 그대로면 true다(UE au.OverrunTimeoutMSec). 두 확인 사이
    // 경과가 stallNanoseconds보다 크면(중단·절전 복귀) 기준을 다시 잡는다.
    Result<void> RequestSwap(const AudioDeviceId& device, AudioDeviceSwapReason reason) noexcept;
    AudioDeviceSwapStatus PollSwap() noexcept;
    bool IsSwapping() const noexcept;
    uint32 PollDeviceEvents() noexcept;
    bool CheckStall(uint64 nowNanoseconds, uint64 stallNanoseconds) noexcept;
    // --- 멈춤(3.62.5절 — 장치를 연 스레드 하나에서 부른다) ---
    //
    // 앱이 뒤로 간 동안 장치를 연 채 backend만 멈춘다(UE SuspendContext). AudioRT는 출력 링이 차면
    // 기다리므로 voice, 스트림, 박자 시계가 그 자리에 남고 다시 시작하면 이어진다.
    // Suspend: 스레드 렌더에서는 장치 작업 스레드가 하고(진행 중인 교체 뒤) waitMs까지 기다린다.
    // 끝났으면 true, 시간이 지났으면 false다(멈추는 일은 이어진다). 멈췄거나 닫은 장치에 부르면
    // true다.
    // Resume: 다시 시작한다. 결과는 교체처럼 PollSwap으로 온다. 멈춘 사이 장치가 사라져 시작하지
    // 못하면 기본 장치로 교체한다(사유 Resumed). 멈추지 않았으면 아무것도 하지 않는다.
    // 멈춘 동안 RequestSwap은 NotReady이고 PollDeviceEvents와 CheckStall은 아무것도 알리지 않는다.
    //
    // 사용 예:
    //   if (!device.Suspend(500)) { /* 멈추는 중 */ }
    //   ...
    //   device.Resume();
    bool Suspend(uint32 waitMs) noexcept;
    void Resume() noexcept;
    bool IsSuspended() const noexcept {
        return suspended_;
    }

    // 실 backend가 있는지(Null로만 연 장치가 아닌지)다.
    bool HasBackend() const noexcept {
        return static_cast<bool>(backend_);
    }

    // 실 backend의 장치 목록이다(게임 스레드 — 열거는 ms 단위일 수 있다, 콘솔용). 교체 중이면 Busy,
    // 실 backend가 없으면 NotReady다.
    Result<uint32> EnumerateDevices(Span<AudioDeviceInfo> out) noexcept;

private:
    // 장치 콜백이 부르는 링 읽기다.
    class RingCallback final : public AudioOutputCallback {
    public:
        explicit RingCallback(AudioOutputRing& ring) noexcept : ring_(ring) {
        }

        void Fill(const AudioOutputView& view) noexcept override {
            ring_.Read(view);
        }

    private:
        AudioOutputRing& ring_;
    };

    Result<void> OpenWith(AudioOutputBackend& backend, const AudioMixerConfig& mixerConfig,
                          const AudioOutputRequest& request) noexcept;
    void CloseActive() noexcept;

    // 교체(AudioDeviceSwap.cpp).
    static void SwapThreadMain(void* context) noexcept;
    void RunSwap() noexcept;
    Result<void> AttachBackend(AudioOutputBackend& backend, const AudioOutputRequest& request,
                               AudioOutputFormat& negotiated) noexcept;
    Result<void> ApplyDeviceTable(const AudioOutputFormat& negotiated) noexcept;
    void StopSwapThread() noexcept;
    // 멈춤(AudioDeviceSuspend.cpp).
    void RunSuspend() noexcept;
    void RunResume() noexcept;
    Result<void> StartSwapThread() noexcept;
    // 스레드 렌더에서 backend Open·Close를 장치 작업 스레드에서 한다(COM 초기화·해제가 한 스레드에
    // 모이게 — 3.50.8절). 스레드가 없으면 부른 스레드에서 한다. 끝날 때까지 기다린다.
    void RunOnDeviceThread(void (*call)(void* context) noexcept, void* context) noexcept;

    // 교체 상태(swapState_)다.
    static constexpr uint32 SwapIdle = 0;
    static constexpr uint32 SwapRunning = 1;
    static constexpr uint32 SwapSucceeded = 2;
    static constexpr uint32 SwapFellBack = 3;

    Allocator& allocator_;
    AudioOutputDeviceOptions options_;
    UniquePtr<AudioOutputBackend> backend_;
    NullAudioOutput null_;
    AudioOutputBackend* active_ = nullptr;
    Optional<AudioMixer> mixer_;
    AudioOutputRing ring_;
    AudioRenderThread render_;
    RingCallback callback_;
    AudioOutputDeviceInfo info_;
    bool started_ = false;
    // 교체 요청(부른 스레드가 쓰고 작업 스레드가 읽는다 — swapWake_가 순서를 잇는다)과 결과(작업
    // 스레드가 쓰고 swapState_ release 뒤 부른 스레드가 읽는다).
    AudioDeviceId swapTarget_;
    AudioDeviceSwapReason swapReason_ = AudioDeviceSwapReason::None;
    uint64 swapStartNanoseconds_ = 0;
    AudioOutputDeviceInfo swapInfo_;
    platform::Atomic<uint32> swapState_;
    platform::Atomic<uint32> swapStop_;
    platform::Semaphore swapWake_{0, 4};
    // 진행 중인 교체가 재개인지다(swapState_ release 전에 쓴다).
    bool resuming_ = false;
    // 멈춤을 요청했는지와 마지막 요청 번호(부른 스레드만), 작업 스레드가 아직 집지 않은 요청
    // 번호(0이면 없음), 마지막으로 끝낸 번호와 그 알림이다.
    bool suspended_ = false;
    uint32 suspendSerial_ = 0;
    platform::Atomic<uint32> suspendPending_;
    platform::Atomic<uint32> suspendFinished_;
    platform::ManualResetEvent suspendDone_;
    // 장치 작업 스레드에 넘긴 동기 호출이다(RunOnDeviceThread).
    void (*deviceCall_)(void* context) noexcept = nullptr;
    void* deviceCallContext_ = nullptr;
    platform::Atomic<uint32> deviceCallPending_;
    platform::ManualResetEvent deviceCallDone_;
    // Null 재시도가 연달아 실패한 수다(첫 실패만 Info — 3.50.8절).
    uint32 retryFailures_ = 0;
    platform::Thread swapThread_;
    bool swapThreadStarted_ = false;
    // 멈춘 콜백 감지 기준이다(CheckStall).
    uint64 stallConsumed_ = 0;
    uint64 stallSince_ = 0;
    uint64 stallLastCheck_ = 0;
    bool stallSuspected_ = false;
};

} // namespace rocks::audio
