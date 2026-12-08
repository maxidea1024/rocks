#pragma once

#include <Audio/BeatClockMath.h>
#include <Audio/BeatTimeline.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <EngineAudio/AudioBeatClock.h>

// 제어 쪽 박자 시계 스케줄러다(Docs/Design/AudioSystem 3.52.2·3.52.4절 AU10a2). 믹서와 무관하다:
// 묶음마다 게임 명령과 frame 문맥(CompletedMixFrame·소비 frame·블록·콜백 크기)을 받아 시계 상태를
// 해석적으로 갱신하고, 명령 단계 이벤트·메트로놈 이벤트·시계 스냅숏을 낸다. 재생 명령(AU10a3)은
// 확정 결과를 부르는 쪽이 받아 믹서 시작 frame으로 넘긴다. 제어 쪽 한 스레드만 쓴다. 할당은
// Initialize뿐이다(이벤트 배열은 부르는 쪽이 용량을 잡는다).
namespace rocks::engine_audio_detail {

// 시계 하나의 tempo 구간 상한(지금 구간 + 확정된 미래 tempo 변경)과 박자표 구간 상한이다.
inline constexpr uint32 MaxBeatTempoSegments = audio::MaxBeatTimelineSegments;
inline constexpr uint32 MaxBeatSignatureSections = audio::MaxBeatTimelineSections;
// 일정 기준 여유 블록의 최소·상한이다(3.52.2절).
inline constexpr uint32 MinBeatScheduleLeadBlocks = 2;
inline constexpr uint32 MaxBeatScheduleLeadBlocks = 8;
// 확정 여유의 묶음 간격 기록 수와 상한(ms)이다.
inline constexpr uint32 BeatIntervalHistory = 32;
inline constexpr uint32 MaxBeatCommitIntervalMs = 100;

enum class BeatControlCommandType : uint8 {
    Create,
    Destroy,
    Start,
    Pause,
    Resume,
    Stop,
    SetSignature,
    Quantized,
    Subscribe,
    Unsubscribe
};

// quantized 명령 종류다(UE EQuartzCommandType 중 구현이 있는 것 — 재생은 AU10a3).
enum class BeatQuantizedKind : uint8 {
    Notify,
    TempoChange,
    TransportReset,
    StartOther,
    // 박자 재생(AU10a3 — 확정은 BeatPlayHooks::commit이 정한다).
    Play
};

// 박자 재생 확정 결과다(제어 문맥이 정한다 — 3.52.4절).
enum class BeatPlayDecision : uint8 {
    // 기한 frame에 시작하도록 넘겼다.
    Started,
    // 다음 경계로 미룬다(사유).
    RescheduleNotReady,
    ReschedulePaused,
    RescheduleLate,
    // 재생이 끝났다(FailIfNotReady 등 — 재생 결과는 문맥이 냈다).
    Ended
};

// 박자 재생을 제어 문맥에 넘기는 hook이다. commit은 확정 때(frame = 기한 또는 늦으면 일정 기준
// frame, deadline = 원래 기한), cancel은 스케줄러가 대기 재생을 취소할 때(시계 정지·삭제·scene
// 제거) 부른다.
struct BeatPlayHooks {
    void* context = nullptr;
    BeatPlayDecision (*commit)(void* context, uint32 playSlot, uint64 frame,
                               uint64 deadline) = nullptr;
    void (*cancel)(void* context, uint32 playSlot) = nullptr;
};

struct BeatControlCommand {
    BeatControlCommandType type = BeatControlCommandType::Create;
    BeatClockId clock;
    // Create: 소유 scene과 설정, 이름(그래프 BeatClock 노드가 찾는다 — 3.57.44절 f7e).
    uint32 scene = 0;
    uint32 sceneEpoch = 0;
    char name[MaxBeatClockNameBytes] = {};
    uint32 nameBytes = 0;
    bool runWhilePaused = false;
    audio::BeatTempo tempo;
    audio::BeatTimeSignature signature;
    // Stop.
    bool cancelPending = false;
    // Quantized.
    BeatCommandId command;
    BeatQuantizedKind quantized = BeatQuantizedKind::Notify;
    audio::BeatBoundary boundary;
    BeatClockId other;
    // Subscribe·Unsubscribe.
    BeatSubscriptionId subscription;
    uint32 durationMask = 0;
    BeatOffset anticipation;
};

// 묶음 하나의 frame 문맥이다.
struct BeatFrameContext {
    uint64 completedMixFrame = 0;
    uint64 audibleMixFrame = 0;
    uint32 blockFrames = 0;
    uint32 callbackFrames = 0;
    // 믹서 lateCommands 누계(늘면 일정 기준 여유를 올린다).
    uint64 lateCommands = 0;
    // 제어 쪽이 frame을 읽은 단조 시각(ns — 게임 쪽 위상 외삽 기준)이다.
    uint64 controlNanoseconds = 0;
    // scene 일시정지 질의다(없으면 일시정지 없음).
    bool (*isScenePaused)(void* context, uint32 scene, uint32 epoch) = nullptr;
    void* sceneContext = nullptr;
};

// 묶음이 싣는 박자 이벤트 하나다.
struct BeatEventRecord {
    bool metronome = false;
    BeatCommandEvent command;
    BeatMetronomeEvent tick;
};

// 시계 하나의 출판용 보기다(3.57.44절 f7e — 엔진이 그래프 시계 칸에 낸다). timeline은 다음
// 스케줄러 호출까지 산다.
struct BeatClockView {
    BeatClockId id;
    uint32 scene = 0;
    uint32 sceneEpoch = 0;
    StringView name;
    bool running = false;
    const audio::BeatTimeline* timeline = nullptr;
};

struct BeatClockSnapshot {
    bool live = false;
    BeatClockId id;
    BeatClockInfo info;
    uint64 controlNanoseconds = 0;
};

class ROCKS_ENGINEAUDIO_API BeatScheduler {
public:
    explicit BeatScheduler(Allocator& allocator) noexcept;

    // 상태를 비우고 rate를 정한다.
    void Initialize(uint32 sampleRate) noexcept;

    // 묶음 하나를 처리한다: 명령 적용 → 대기 기한 갱신 → 확정 → 시작 통지 → 메트로놈 → 스냅숏.
    // events에 이벤트를 더하고(메트로놈은 MaxBeatEventsPerBatch까지), snapshots에 시계 상태를 쓴다.
    // (재생 hook이 없는 형태 — 시험. 엔진은 아래 세 단계를 나눠 부른다.)
    void Process(Span<const BeatControlCommand> commands, const BeatFrameContext& frames,
                 Array<BeatEventRecord>& events,
                 BeatClockSnapshot (&snapshots)[MaxBeatClocks]) noexcept;

    // 묶음 앞: 일정 기준 frame·확정 여유, scene 일시정지, 게임 명령. hooks는 이 묶음 동안 쓴다.
    void BeginBatch(Span<const BeatControlCommand> commands, const BeatFrameContext& frames,
                    const BeatPlayHooks& hooks, Array<BeatEventRecord>& events) noexcept;
    // 재생 하나를 대기에 넣는다(BeginBatch 뒤, CommitBatch 앞 — 재생 수락 때). 시계가 없거나
    // cancelIfClockNotRunning으로 거부되면 false다(FailedToQueue를 냈다).
    bool QueuePlay(uint32 playSlot, BeatClockId clock, BeatCommandId command,
                   const audio::BeatBoundary& boundary, Array<BeatEventRecord>& events) noexcept;
    // 확정할 명령을 확정한다(재생은 hooks.commit — voice 배정 전).
    void CommitBatch(Array<BeatEventRecord>& events) noexcept;
    // 묶음 끝: 시작 통지·무효화·메트로놈·정리·스냅숏.
    void EndBatch(const BeatFrameContext& frames, Array<BeatEventRecord>& events,
                  BeatClockSnapshot (&snapshots)[MaxBeatClocks]) noexcept;
    // 재생이 대기 중에 끝났다(Stop·scene 제거 등): 그 박자 명령을 Canceled로 끝낸다(hook을 부르지
    // 않는다).
    void CancelPlay(uint32 playSlot, Array<BeatEventRecord>& events) noexcept;

    // slot 시계의 보기다(산 시계가 아니면 거짓).
    bool ViewClock(uint32 slot, BeatClockView& out) const noexcept;

    // 진단(3.52.5절)이다.
    uint32 ClockCount() const noexcept;
    uint64 Reschedules() const noexcept {
        return reschedules_;
    }

    // scene을 지운다: 그 scene 소유 시계를 지우고 대기 명령을 Canceled로 낸다.
    void RemoveScene(uint32 scene, uint32 epoch, Array<BeatEventRecord>& events) noexcept;

    // 지금 일정 기준 frame이다(마지막 Process 기준 — 시험·진단).
    uint64 SchedulingFrame() const noexcept {
        return schedulingFrame_;
    }

    uint32 PendingCount() const noexcept;
    uint64 DeferredEvents() const noexcept {
        return deferredEvents_;
    }

    // 묶음 이벤트 배열이 차서 잃은 이벤트 수다(진단 — 0이어야 한다).
    uint64 DroppedEvents() const noexcept {
        return droppedEvents_;
    }

private:
    // 시간축 구간·박자표 구간이다(Audio 공용 — 3.57.44절 f7e, 그래프 노드가 같은 계산을 쓴다).
    using Segment = audio::BeatTimelineSegment;
    using Section = audio::BeatTimelineSection;

    struct Clock {
        bool live = false;
        uint32 generation = 0;
        uint32 scene = 0;
        uint32 sceneEpoch = 0;
        char name[MaxBeatClockNameBytes] = {};
        uint32 nameBytes = 0;
        bool runWhilePaused = false;
        BeatClockRunState state = BeatClockRunState::Stopped;
        bool userPaused = false;
        bool scenePaused = false;
        // 정지 중 시작할 때 쓰는 tempo(만든 때 값 → 마지막으로 효력이 난 tempo)다.
        double restFramesPerTick = 0.0;
        // tempo 구간·박자표 구간이다.
        audio::BeatTimeline timeline;
        // 일시정지 중 바꾼 박자표(재개 때 기준 tick이 닿는 frame에 연다)다.
        bool deferredSection = false;
        Section deferred;
        // transport 재설정 횟수(CurrentTimeRelative 목표 tick의 유효성)다.
        uint32 transportEpoch = 0;
    };

    struct Pending {
        bool live = false;
        BeatCommandId id;
        uint32 clock = 0;
        BeatQuantizedKind kind = BeatQuantizedKind::Notify;
        audio::BeatBoundary boundary;
        audio::BeatTempo tempo;
        BeatClockId other;
        // Play: 재생 기록 칸과 다시 찾을 때의 가장 이른 frame(미룬 뒤 같은 경계를 다시 고르지
        // 않게)이다.
        uint32 playSlot = 0;
        uint64 minFrom = 0;
        // 이번 묶음에 미뤘다(같은 묶음에서 다시 고르지 않는다 — BeginBatch가 푼다).
        bool held = false;
        uint64 sequence = 0;
        bool deadlineValid = false;
        uint64 deadline = 0;
        // CurrentTimeRelative: 등록 때 정한 목표 tick(일시정지·tempo 변경에도 남은 tick을 잇는다).
        bool hasTarget = false;
        double targetTicks = 0.0;
        uint32 targetEpoch = 0;
        bool committed = false;
        uint64 effectiveFrame = 0;
        bool late = false;
    };

    struct Subscription {
        bool live = false;
        BeatSubscriptionId id;
        uint32 clock = 0;
        uint32 durationMask = 0;
        BeatOffset anticipation;
        // 이미 알린 마지막 frame(포함)이다.
        uint64 marker = 0;
        // 이번 묶음의 무효화(구독당 묶음당 하나로 합친다 — 가장 이른 afterFrame)다.
        bool revokePending = false;
        uint64 revokeAfter = 0;
    };

    Clock* FindClock(BeatClockId id) noexcept;
    uint32 SlotOf(const Clock& clock) const noexcept;
    void ApplyCommand(const BeatControlCommand& command, Array<BeatEventRecord>& events) noexcept;
    bool ApplyQuantized(const BeatControlCommand& command, Clock& clock,
                        Array<BeatEventRecord>& events, uint32 playSlot = 0) noexcept;
    void CancelPending(Pending& pending, Array<BeatEventRecord>& events, uint64 frame) noexcept;
    void StartClock(Clock& clock, uint64 frame) noexcept;
    void PauseClock(Clock& clock, uint64 frame, Array<BeatEventRecord>& events) noexcept;
    void ResumeClock(Clock& clock, uint64 frame) noexcept;
    void StopClock(uint32 slot, bool cancelPending, Array<BeatEventRecord>& events) noexcept;
    void DestroyClock(uint32 slot, Array<BeatEventRecord>& events) noexcept;
    void ApplySignature(uint32 slot, const audio::BeatTimeSignature& signature) noexcept;
    void ApplyPauseState(uint32 slot, Array<BeatEventRecord>& events) noexcept;
    void UpdateScenePause(const BeatFrameContext& frames, Array<BeatEventRecord>& events) noexcept;
    void UncommitFuture(uint32 slot, uint64 frame, bool cancel,
                        Array<BeatEventRecord>& events) noexcept;
    void RecomputeDeadlines(uint32 slot) noexcept;
    void AssignDeadline(Pending& pending) noexcept;
    void CommitDue(Array<BeatEventRecord>& events) noexcept;
    void ApplyCommitted(Pending& pending, Array<BeatEventRecord>& events) noexcept;
    void DeliverStarted(Array<BeatEventRecord>& events) noexcept;
    void EmitRevocations(Array<BeatEventRecord>& events) noexcept;
    void EmitMetronome(Array<BeatEventRecord>& events) noexcept;
    void Revoke(uint32 slot, uint64 afterFrame) noexcept;
    void Prune(Clock& clock, uint64 frame) noexcept;
    void WriteSnapshots(const BeatFrameContext& frames,
                        BeatClockSnapshot (&snapshots)[MaxBeatClocks]) noexcept;

    // 시간축: frame 위치의 구간을 끼워 넣는다(뒤 구간은 지우지 않고 시작 tick·누계를 다시 맞춘다 —
    // transport 시작 구간은 0에서 연다).
    void InsertSegment(Clock& clock, const Segment& segment) noexcept;
    void InsertSection(Clock& clock, const Section& section) noexcept;
    uint32 SegmentIndexAt(const Clock& clock, uint64 frame) const noexcept;
    const Section& SectionAt(const Clock& clock, uint64 frame) const noexcept;
    double TicksAt(const Clock& clock, uint64 frame) const noexcept;
    uint64 ElapsedAt(const Clock& clock, uint64 frame) const noexcept;
    // frame에서 효력이 있는 tempo(멈춤 구간은 그 앞 실행 구간의 값)다.
    double FramesPerTickAt(const Clock& clock, uint64 frame) const noexcept;
    // fromFrame 이상의 첫 경계 frame이다(구간을 넘으면 다음 구간에서 다시 찾고, 멈춤 구간은
    // 건너뛴다).
    bool NextBoundary(const Clock& clock, const audio::BeatBoundary& boundary, uint64 fromFrame,
                      uint64& out) const noexcept;
    // fromFrame 이상에서 transport가 ticks에 닿는 frame이다(멈춤 구간은 건너뛴다).
    bool FrameAtTicks(const Clock& clock, double ticks, uint64 fromFrame,
                      uint64& out) const noexcept;
    audio::BeatTransport TransportAt(const Clock& clock, uint64 frame) const noexcept;
    uint64 AnticipationFrames(const Clock& clock, const BeatOffset& offset) const noexcept;
    void Push(Array<BeatEventRecord>& events, const BeatEventRecord& record) noexcept;
    void PushCommandEvent(Array<BeatEventRecord>& events, const Pending& pending,
                          BeatCommandEventKind kind, uint64 mixFrame,
                          BeatRescheduleReason reason = BeatRescheduleReason::None) noexcept;

    uint32 sampleRate_ = 0;
    Clock clocks_[MaxBeatClocks];
    Array<Pending> pending_;
    Subscription subscriptions_[MaxBeatSubscriptions];
    uint64 sequence_ = 0;
    uint64 schedulingFrame_ = 0;
    uint64 commitHorizon_ = 0;
    uint64 lastCompleted_ = 0;
    bool haveLastCompleted_ = false;
    uint64 intervals_[BeatIntervalHistory] = {};
    uint32 intervalCursor_ = 0;
    uint32 extraLeadBlocks_ = 0;
    uint64 lastLateCommands_ = 0;
    uint64 deferredEvents_ = 0;
    uint64 droppedEvents_ = 0;
    uint64 reschedules_ = 0;
    BeatPlayHooks hooks_;
};

} // namespace rocks::engine_audio_detail
