#pragma once

#include <Audio/AudioBuffer.h>
#include <Audio/AudioGenerator.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>
#include <VoiceChat/VoiceCodec.h>
#include <VoiceChat/VoiceDelayEstimator.h>
#include <VoiceChat/VoicePacket.h>

// 말하는 사람 하나의 받은 묶음을 소리로 만든다(Docs/Design/AudioSystem 3.69.5절). 게임 스레드가
// Push로 넣은 묶음을 생성기가 AudioRT에서 순서와 시간에 맞춰 푼다. 잃은 20 ms는 다음 묶음의 FEC나
// 손실 은닉으로 채우고, 아직 오지 않은 것이면 기다린다(그만큼 지연이 는다).
//
// 사용 예:
//   auto receiver = VoiceReceiver::TryCreate(allocator, Move(decoder), {});
//   receiver.Value()->BeginPlayback();
//   auto generator = receiver.Value()->CreateGenerator(allocator);   // 믹서 생성기 칸에 등록
//   ...
//   receiver.Value()->Update(nowNanoseconds);                        // 묶음마다 한 번
//   (void)receiver.Value()->Push(bytes, arrivalNanoseconds);
//   ShowSpeaking(talker, receiver.Value()->IsTalking(nowNanoseconds));
//
// 스레드: Update·Push·IsTalking·설정·BeginPlayback은 게임 스레드, CreateGenerator는 아무 스레드,
// 생성기는 AudioRT, Level·Stats는 어느 스레드든 부른다. 생성기는 이 객체를 SharedPtr로 들고 있어
// 재생이 끊겨도 상태가 남는다.
namespace rocks::voicechat {

struct VoiceReceiverSettings {
    // 재생 지연의 범위다(ms). 0보다 크고 min ≤ max ≤ 500이어야 한다.
    uint32 minDelayMilliseconds = 40;
    uint32 maxDelayMilliseconds = 300;
};

// 누계와 지금 값이다(relaxed — 진단).
struct VoiceReceiverStats {
    // 형식이 맞는 묶음이다.
    uint64 received = 0;
    // 낸 뒤에 왔거나 두 번 온 묶음이다.
    uint64 late = 0;
    uint64 duplicate = 0;
    // 링이 꽉 차 버린 묶음, 재생이 멈춘 동안 버린 묶음이다.
    uint64 overflow = 0;
    uint64 notRendered = 0;
    // 20 ms를 어떻게 냈는지다. starved는 아직 오지 않아 기다리며 낸 것이다.
    uint64 decoded = 0;
    uint64 recovered = 0;
    uint64 concealed = 0;
    uint64 starved = 0;
    // 지연을 줄이거나 긴 손실을 넘으려고 건너뛴 20 ms다.
    uint64 skipped = 0;
    // 칸 번호가 뒤로 가 새로 시작한 수다.
    uint64 restarted = 0;
    // 지금 말의 모인 소리와 목표 지연이다.
    uint32 bufferedMilliseconds = 0;
    uint32 targetMilliseconds = 0;
};

class ROCKS_VOICECHAT_API VoiceReceiver final : public EnableSharedFromThis<VoiceReceiver> {
    struct ConstructKey {
        explicit ConstructKey() noexcept = default;
    };

public:
    // 오류: decoder null이나 settings 범위 밖 InvalidArgument, 할당 실패.
    [[nodiscard]] static Result<SharedPtr<VoiceReceiver>>
    TryCreate(Allocator& allocator, UniquePtr<VoiceDecoder> decoder,
              const VoiceReceiverSettings& settings) noexcept;

    // TryCreate 전용이다.
    VoiceReceiver(ConstructKey key, UniquePtr<VoiceDecoder> decoder,
                  const VoiceReceiverSettings& settings) noexcept;

    VoiceReceiver(const VoiceReceiver&) = delete;
    VoiceReceiver& operator=(const VoiceReceiver&) = delete;

    // --- 게임 스레드 ---

    // 받은 묶음을 넣는다. arrivalNanoseconds는 네트워크에서 받은 시각(단조 시계)이다. 형식이
    // 틀리면 CorruptData다. 늦었거나 자리가 없어 버린 것은 오류가 아니라 계수로 남는다.
    Result<void> Push(Span<const uint8> bytes, uint64 arrivalNanoseconds) noexcept;
    // 묶음마다 Push보다 먼저 부른다. 생성기가 500 ms 넘게 불리지 않았는지 보고, 그랬으면 쌓인 말을
    // 버리게 한다. nowNanoseconds는 지금 시각(단조 시계)이다 — 묶음이 도착한 시각이 아니다.
    void Update(uint64 nowNanoseconds) noexcept;
    // 지금 말하는 중인가다. 도착으로 판정하므로 재생이 멈춰도 끝난다.
    bool IsTalking(uint64 nowNanoseconds) const noexcept;
    // 다음 말부터 쓴다. 범위 밖이면 InvalidArgument다.
    Result<void> SetSettings(const VoiceReceiverSettings& settings) noexcept;
    // 출력이 한 번에 요구하는 가장 큰 frame 수(48 kHz)다. 목표 지연의 아래쪽 한계에 더한다(지연은
    // 500 ms를 넘지 않는다).
    void SetPlaybackBurst(uint32 frames) noexcept;
    // 재생을 시작하기 바로 앞에 부른다. 앞의 생성기는 그때부터 0을 내고, 이 뒤에 Push한 묶음은 새
    // 생성기가 낸다.
    void BeginPlayback() noexcept;
    // 이 수신기를 읽는 생성기(mono, 48 kHz, 끝을 모름)를 만든다. 엔진은 제어 스레드에서 부른다. 한
    // 번에 하나만 소리를 낸다 — 새로 만들면 앞의 생성기는 그때부터 0을 낸다. 오류는 할당 실패다.
    Result<UniquePtr<audio::AudioGenerator>> CreateGenerator(Allocator& allocator) noexcept;

    // --- 어느 스레드든 ---

    // 지금 내는 소리의 크기(peak 진폭, 천천히 내려간다)다.
    float Level() const noexcept;
    VoiceReceiverStats Stats() const noexcept;

private:
    class Generator;

    static constexpr uint32 SlotCount = 64;
    static constexpr uint32 SlotMask = SlotCount - 1;

    enum class State : uint8 {
        Idle,
        Buffering,
        Talking
    };

    struct Slot {
        uint16 size = 0;
        uint8 bytes[MaxVoicePacketBytes] = {};
    };

    struct WindowSlot {
        bool valid = false;
        VoicePacketHeader header;
        uint16 size = 0;
        uint8 payload[MaxVoicePayloadBytes] = {};

        Span<const uint8> Payload() const noexcept {
            return Span<const uint8>(payload, size);
        }
    };

    // --- AudioRT ---
    void Generate(uint32 token, const audio::PlanarView& out) noexcept;
    void RestartPlayback() noexcept;
    void DrainRing() noexcept;
    void Insert(const VoicePacketView& packet) noexcept;
    void ClearWindow(uint16 firstFrame) noexcept;
    // 낼 번호를 frame으로 옮기고 지나간 칸을 비운다.
    void AdvanceTo(uint16 frame) noexcept;
    // floor_부터 가장 앞선 묶음(없으면 null)이다. talk이 음수가 아니면 그 말의 것만 본다.
    const WindowSlot* FirstInWindow(int32 talk) const noexcept;
    const WindowSlot* NewestOfTalk() const noexcept;
    uint32 BufferedFrames() const noexcept;
    // Buffering을 끝낼 수 있으면 Talking으로 바꾼다.
    bool TryStartTalking() noexcept;
    // block_에 20 ms를 낸다.
    void ProduceBlock() noexcept;
    void ReduceDelay() noexcept;
    void SkipFrames(uint32 frames) noexcept;
    void ResetSlack() noexcept;
    uint32 TargetFrames() const noexcept;
    void PlaySlot(WindowSlot& slot) noexcept;
    void FillMissing() noexcept;
    void SmoothJoin() noexcept;
    void Count(VoiceDecodeResult result) noexcept;

    WindowSlot& SlotOf(uint16 frame) noexcept {
        return window_[frame & SlotMask];
    }

    const WindowSlot& SlotOf(uint16 frame) const noexcept {
        return window_[frame & SlotMask];
    }

    // 게임 스레드의 상태다.
    VoiceDelayEstimator estimator_;
    VoiceReceiverSettings settings_;
    uint32 playbackBurst_ = 0;
    uint64 lastArrival_ = 0;
    uint64 lastRenderChange_ = 0;
    uint32 lastRenderCalls_ = 0;
    bool anyArrival_ = false;
    bool lastOfTalk_ = false;
    bool stalled_ = false;
    // 다음 Update부터 멈춤을 다시 잰다(처음과 새 생성기).
    bool restartStallClock_ = true;

    // 게임 스레드에서 AudioRT로 가는 묶음 링(SPSC)이다.
    Slot ring_[SlotCount];
    alignas(CacheLineSize) platform::Atomic<uint32> written_{0};
    alignas(CacheLineSize) platform::Atomic<uint32> read_{0};
    // 재생이 멈춰 링을 비우라는 요청의 번호와 비울 끝 위치(요청보다 먼저 쓴다), 목표 지연(ms), 읽을
    // 권한을 가진 생성기의 번호다.
    platform::Atomic<uint32> flushRequests_{0};
    platform::Atomic<uint32> flushPosition_{0};
    platform::Atomic<uint32> target_{InitialVoiceDelayMilliseconds};
    platform::Atomic<uint32> consumer_{0};
    platform::Atomic<uint32> renderCalls_{0};
    platform::Atomic<uint32> rendering_{0};
    platform::Atomic<uint32> restartRequested_{0};

    // AudioRT의 상태다.
    UniquePtr<VoiceDecoder> decoder_;
    WindowSlot window_[SlotCount];
    float block_[VoiceFrameSamples] = {};
    uint32 blockRead_ = VoiceFrameSamples;
    State state_ = State::Idle;
    bool anyInserted_ = false;
    bool resetDecoder_ = true;
    bool joinPending_ = false;
    bool wasQuiet_ = false;
    uint32 activeToken_ = 0;
    uint32 flushesDone_ = 0;
    // 다음에 낼 칸 번호다. 이보다 앞은 늦은 묶음이다.
    uint16 floor_ = 0;
    uint8 talk_ = 0;
    uint8 decodedTalk_ = VoiceTalkNumberCount;
    // 이어서 은닉한 수와, 이 말을 시작할 때의 목표 지연(20 ms 수), Buffering에서 지난 frame이다.
    uint32 concealRun_ = 0;
    uint32 targetFrames_ = 0;
    // 지금 창과 앞 창에서 가장 적게 모였던 양, 지금 창에서 센 20 ms 수다(ReduceDelay).
    uint32 lowestBuffered_ = 0;
    uint32 previousLowestBuffered_ = 0;
    uint32 slackFrames_ = 0;
    uint32 bufferingElapsed_ = 0;
    uint64 renderedFrames_ = 0;
    uint64 lastInsertFrame_ = 0;
    float lastSample_ = 0.0f;
    float level_ = 0.0f;

    platform::Atomic<uint32> levelBits_{0};
    platform::Atomic<uint32> bufferedMilliseconds_{0};
    platform::Atomic<uint64> received_{0};
    platform::Atomic<uint64> late_{0};
    platform::Atomic<uint64> duplicate_{0};
    platform::Atomic<uint64> overflow_{0};
    platform::Atomic<uint64> notRendered_{0};
    platform::Atomic<uint64> decoded_{0};
    platform::Atomic<uint64> recovered_{0};
    platform::Atomic<uint64> concealed_{0};
    platform::Atomic<uint64> starved_{0};
    platform::Atomic<uint64> skipped_{0};
    platform::Atomic<uint64> restarted_{0};
};

} // namespace rocks::voicechat
