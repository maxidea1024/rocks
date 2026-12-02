#include "../Private/AudioBeatScheduler.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// AU10a2 제어 쪽 박자 스케줄러 시험이다(Docs/Design/AudioSystem 3.52.2·3.52.4절): 믹서 없이 frame
// 문맥만 넣어 시작·경계 Notify의 Queued → AboutToStart → Started, 확정 전 tempo 변경의 기한 재계산,
// 늦은 확정, Stop(cancel)·scene 제거의 Canceled, 일시정지의 기한 멈춤과 재개, 메트로놈 경계·선행
// 통지·무효화(revoked), 묶음당 이벤트 상한과 순서 유지를 본다. 48 kHz·블록 256·콜백 256이라 일정
// 기준 frame은 CompletedMixFrame + 512다.
using namespace rocks;
namespace audio_beat_scheduler_tests_file {

using namespace rocks::engine_audio_detail;

namespace {

constexpr uint32 Rate = 48000;
constexpr uint32 Block = 256;
// 묶음 하나가 진행하는 frame(블록 3개 — 약 16 ms)이다.
constexpr uint64 Step = 768;
constexpr uint64 Lead = 512;
// 120 BPM의 tick당 frame과 bar·beat frame이다.
constexpr uint64 FramesPerTick120 = 3000;
constexpr uint64 Beat120 = 8 * FramesPerTick120;
constexpr uint64 Bar120 = 32 * FramesPerTick120;
constexpr uint32 MaxSteps = 400;

struct Harness {
    explicit Harness(Allocator& allocator) noexcept
        : scheduler(allocator), events(allocator), commands(allocator), log(allocator) {
        scheduler.Initialize(Rate);
        REQUIRE(events.TryReserve(MaxBeatEventsPerBatch * 4));
    }

    // 쌓은 명령으로 묶음 하나를 처리하고 frame을 진행한다.
    void Run(uint64 advance = Step) noexcept {
        BeatFrameContext frames;
        frames.completedMixFrame = completed;
        frames.audibleMixFrame = completed;
        frames.blockFrames = Block;
        frames.callbackFrames = callbackFrames;
        frames.lateCommands = lateCommands;
        frames.isScenePaused = [](void* context, uint32, uint32) noexcept {
            return *static_cast<bool*>(context);
        };
        frames.sceneContext = &scenePaused;
        events.Clear();
        scheduler.Process(Span<const BeatControlCommand>(commands.Data(), commands.Size()), frames,
                          events, snapshots);
        commands.Clear();
        for (const BeatEventRecord& record : events) {
            (void)log.TryPushBack(record);
        }

        completed += advance;
    }

    // 재생 hook과 함께 묶음 하나를 처리한다(queuePlay면 재생 하나를 대기에 넣는다).
    void RunHooked(const BeatPlayHooks& hooks, bool queuePlay = false, uint32 playSlot = 0,
                   BeatCommandId command = {}, BeatClockId clock = {},
                   const audio::BeatBoundary& boundary = {}) noexcept {
        BeatFrameContext frames;
        frames.completedMixFrame = completed;
        frames.audibleMixFrame = completed;
        frames.blockFrames = Block;
        frames.callbackFrames = callbackFrames;
        events.Clear();
        scheduler.BeginBatch(Span<const BeatControlCommand>(commands.Data(), commands.Size()),
                             frames, hooks, events);
        commands.Clear();
        if (queuePlay) {
            (void)scheduler.QueuePlay(playSlot, clock, command, boundary, events);
        }

        scheduler.CommitBatch(events);
        scheduler.EndBatch(frames, events, snapshots);
        for (const BeatEventRecord& record : events) {
            (void)log.TryPushBack(record);
        }

        completed += Step;
    }

    void Push(const BeatControlCommand& command) noexcept {
        REQUIRE(commands.TryPushBack(command));
    }

    BeatControlCommand Create(BeatClockId id, double bpm = 120.0) noexcept {
        BeatControlCommand command;
        command.type = BeatControlCommandType::Create;
        command.clock = id;
        command.scene = 1;
        command.sceneEpoch = 1;
        command.tempo = audio::BeatTempo::Bpm(bpm);
        return command;
    }

    BeatControlCommand Simple(BeatControlCommandType type, BeatClockId id) noexcept {
        BeatControlCommand command;
        command.type = type;
        command.clock = id;
        return command;
    }

    BeatControlCommand Quantized(BeatClockId id, BeatCommandId commandId, BeatQuantizedKind kind,
                                 audio::BeatQuantization quantization,
                                 bool fireOnClockStart = false) noexcept {
        BeatControlCommand command;
        command.type = BeatControlCommandType::Quantized;
        command.clock = id;
        command.command = commandId;
        command.quantized = kind;
        command.boundary.quantization = quantization;
        command.boundary.fireOnClockStart = fireOnClockStart;
        return command;
    }

    // 명령 이벤트(kind)가 있으면 그 frame을, 없으면 false다.
    bool Find(BeatCommandId id, BeatCommandEventKind kind, uint64& frame,
              bool* late = nullptr) const noexcept {
        for (const BeatEventRecord& record : log) {
            if (!record.metronome && record.command.command == id && record.command.kind == kind) {
                frame = record.command.mixFrame;
                if (late != nullptr) {
                    *late = record.command.late;
                }

                return true;
            }
        }

        return false;
    }

    void RunUntil(BeatCommandId id, BeatCommandEventKind kind) noexcept {
        uint64 frame = 0;
        for (uint32 step = 0; step < MaxSteps && !Find(id, kind, frame); ++step) {
            Run();
        }
    }

    BeatScheduler scheduler;
    Array<BeatEventRecord> events;
    Array<BeatControlCommand> commands;
    Array<BeatEventRecord> log;
    BeatClockSnapshot snapshots[MaxBeatClocks];
    uint64 completed = 0;
    uint64 lateCommands = 0;
    uint32 callbackFrames = Block;
    bool scenePaused = false;
};

constexpr BeatClockId ClockA{0, 1};
constexpr BeatClockId ClockB{1, 1};
constexpr BeatCommandId CommandA{0, 1};
constexpr BeatCommandId CommandB{1, 1};

} // namespace

// 시작은 일정 기준 frame(512)이고, fireOnClockStart 거짓의 다음 bar는 512 + 96000이다. 단계는
// Queued → AboutToStart → Started(그 frame)이다.
TEST(EngineAudio_BeatSchedulerNotifyAtBar) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    harness.Push(harness.Quantized(ClockA, CommandA, BeatQuantizedKind::Notify,
                                   audio::BeatQuantization::Bar));
    harness.Run();
    CHECK(harness.snapshots[0].live &&
          harness.snapshots[0].info.state == BeatClockRunState::Running);
    CHECK(harness.snapshots[0].info.beatsPerMinute > 119.9);
    uint64 frame = 0;
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Queued, frame) && frame == Lead);
    harness.RunUntil(CommandA, BeatCommandEventKind::Started);
    uint64 about = 0;
    CHECK(harness.Find(CommandA, BeatCommandEventKind::AboutToStart, about) &&
          about == Lead + Bar120);
    bool late = true;
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Started, frame, &late) &&
          frame == Lead + Bar120 && !late);
    CHECK(harness.scheduler.PendingCount() == 0);
}

// 확정 전 tempo 변경은 대기 Notify의 기한을 새 tempo로 다시 센다: 다음 beat(24512)에 240 BPM이 되면
// 다음 bar는 24512 + 24 tick × 1500 = 60512다(바꾸지 않았으면 96512).
TEST(EngineAudio_BeatSchedulerTempoChangeRecomputes) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    harness.Push(harness.Quantized(ClockA, CommandA, BeatQuantizedKind::Notify,
                                   audio::BeatQuantization::Bar));
    BeatControlCommand tempo = harness.Quantized(ClockA, CommandB, BeatQuantizedKind::TempoChange,
                                                 audio::BeatQuantization::Beat);
    tempo.boundary.reference = audio::BeatReference::CurrentTimeRelative;
    tempo.tempo = audio::BeatTempo::Bpm(240.0);
    harness.Push(tempo);
    harness.Run();
    harness.RunUntil(CommandA, BeatCommandEventKind::Started);
    uint64 frame = 0;
    CHECK(harness.Find(CommandB, BeatCommandEventKind::Started, frame) && frame == Lead + Beat120);
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Started, frame) &&
          frame == Lead + Beat120 + 24 * 1500);
}

// 늦은 확정: 묶음 사이에 frame이 기한을 지나면 일정 기준 frame에 적용하고 late 표시다.
TEST(EngineAudio_BeatSchedulerLateCommit) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    BeatControlCommand beat = harness.Quantized(ClockA, CommandA, BeatQuantizedKind::Notify,
                                                audio::BeatQuantization::Beat);
    beat.boundary.reference = audio::BeatReference::CurrentTimeRelative;
    harness.Push(beat);
    harness.Run(Lead + Beat120 + 10000);
    harness.Run();
    uint64 frame = 0;
    bool late = false;
    CHECK(harness.Find(CommandA, BeatCommandEventKind::AboutToStart, frame, &late) && late);
    CHECK(frame == Lead + Beat120 + 10000 + Lead);
    harness.RunUntil(CommandA, BeatCommandEventKind::Started);
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Started, frame, &late) && late);
}

// Stop(cancel)과 scene 제거는 대기 명령을 Canceled로 끝낸다.
TEST(EngineAudio_BeatSchedulerCancel) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Create(ClockB));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockB));
    harness.Push(harness.Quantized(ClockA, CommandA, BeatQuantizedKind::Notify,
                                   audio::BeatQuantization::Bar));
    harness.Push(harness.Quantized(ClockB, CommandB, BeatQuantizedKind::Notify,
                                   audio::BeatQuantization::Bar));
    harness.Run();
    BeatControlCommand stop = harness.Simple(BeatControlCommandType::Stop, ClockA);
    stop.cancelPending = true;
    harness.Push(stop);
    harness.Run();
    uint64 frame = 0;
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Canceled, frame));
    CHECK(harness.snapshots[0].info.state == BeatClockRunState::Stopped);
    harness.events.Clear();
    harness.scheduler.RemoveScene(1, 1, harness.events);
    for (const BeatEventRecord& record : harness.events) {
        (void)harness.log.TryPushBack(record);
    }

    CHECK(harness.Find(CommandB, BeatCommandEventKind::Canceled, frame));
    harness.Run();
    CHECK(!harness.snapshots[0].live && !harness.snapshots[1].live);
}

// 등록 때 시계가 멈춰 있으면 cancelIfClockNotRunning은 FailedToQueue, resumeClockOnQueued는
// 시작한다.
TEST(EngineAudio_BeatSchedulerQueueFlags) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    BeatControlCommand cancel = harness.Quantized(ClockA, CommandA, BeatQuantizedKind::Notify,
                                                  audio::BeatQuantization::Bar);
    cancel.boundary.cancelIfClockNotRunning = true;
    harness.Push(cancel);
    BeatControlCommand resume = harness.Quantized(ClockA, CommandB, BeatQuantizedKind::Notify,
                                                  audio::BeatQuantization::Bar);
    resume.boundary.resumeClockOnQueued = true;
    harness.Push(resume);
    harness.Run();
    uint64 frame = 0;
    CHECK(harness.Find(CommandA, BeatCommandEventKind::FailedToQueue, frame));
    CHECK(harness.snapshots[0].info.state == BeatClockRunState::Running);
    harness.RunUntil(CommandB, BeatCommandEventKind::Started);
    CHECK(harness.Find(CommandB, BeatCommandEventKind::Started, frame) && frame == Lead + Bar120);
}

// 일시정지(scene)는 대기 기한을 멈추고, 재개하면 재개 frame부터 다시 센다(transport는 이어짐).
TEST(EngineAudio_BeatSchedulerPauseFreezes) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    harness.Push(harness.Quantized(ClockA, CommandA, BeatQuantizedKind::Notify,
                                   audio::BeatQuantization::Bar));
    harness.Run();
    // 4 묶음(3072 frame) 뒤 일시정지, 10 묶음 동안 멈춤.
    for (uint32 step = 0; step < 4; ++step) {
        harness.Run();
    }

    harness.scenePaused = true;
    harness.Run();
    const uint64 pausedAt = harness.completed - Step + Lead;
    CHECK(harness.snapshots[0].info.state == BeatClockRunState::Paused);
    for (uint32 step = 0; step < 10; ++step) {
        harness.Run();
    }

    harness.scenePaused = false;
    harness.Run();
    const uint64 resumedAt = harness.completed - Step + Lead;
    harness.RunUntil(CommandA, BeatCommandEventKind::Started);
    uint64 frame = 0;
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Started, frame));
    // 멈춘 동안의 frame만큼 늦다.
    CHECK(frame == Lead + Bar120 + (resumedAt - pausedAt));
}

// 메트로놈: Beat 경계마다(시작 frame 포함) 이벤트이고, 선행 통지는 경계보다 앞선 묶음에 나간다.
// tempo 변경이 이미 알린 경계를 무효로 한다(revoked 뒤 다시 알림).
TEST(EngineAudio_BeatSchedulerMetronome) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    BeatControlCommand subscribe = harness.Simple(BeatControlCommandType::Subscribe, ClockA);
    subscribe.subscription = BeatSubscriptionId{0, 1};
    subscribe.durationMask = 1u << static_cast<uint32>(audio::BeatQuantization::Beat);
    subscribe.anticipation.note = audio::BeatQuantization::Bar;
    harness.Push(subscribe);
    harness.Run();
    // 첫 묶음에 시작 frame(512)과 한 bar 앞까지(선행)의 beat가 나간다.
    uint32 beats = 0;
    bool sawAnticipated = false;
    uint64 lastFrame = 0;
    for (const BeatEventRecord& record : harness.log) {
        if (record.metronome && !record.tick.revoked) {
            CHECK(record.tick.mixFrame >= lastFrame);
            lastFrame = record.tick.mixFrame;
            ++beats;
            sawAnticipated = sawAnticipated || record.tick.anticipated;
        }
    }

    CHECK(beats == 5); // 512, +24000 × 4(bar 끝 포함)
    CHECK(sawAnticipated);
    // 다음 beat에 tempo를 바꾸면 이미 알린 뒤 경계가 무효다.
    BeatControlCommand tempo = harness.Quantized(ClockA, CommandA, BeatQuantizedKind::TempoChange,
                                                 audio::BeatQuantization::Beat);
    tempo.boundary.reference = audio::BeatReference::CurrentTimeRelative;
    tempo.tempo = audio::BeatTempo::Bpm(60.0);
    harness.Push(tempo);
    harness.RunUntil(CommandA, BeatCommandEventKind::AboutToStart);
    bool revoked = false;
    for (const BeatEventRecord& record : harness.log) {
        revoked = revoked || (record.metronome && record.tick.revoked &&
                              record.tick.afterMixFrame == Lead + Beat120);
    }

    CHECK(revoked);
}

// 묶음당 이벤트 상한: 아주 빠른 Tick 구독은 256개에서 끊고 다음 묶음이 순서대로 잇는다.
TEST(EngineAudio_BeatSchedulerEventBudget) {
    SystemAllocator allocator;
    Harness harness(allocator);
    BeatControlCommand create = harness.Create(ClockA);
    create.tempo = audio::BeatTempo::Frames(1.0);
    harness.Push(create);
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    BeatControlCommand subscribe = harness.Simple(BeatControlCommandType::Subscribe, ClockA);
    subscribe.subscription = BeatSubscriptionId{0, 1};
    subscribe.durationMask = 1u << static_cast<uint32>(audio::BeatQuantization::Tick);
    // 선행 통지 25 ms(1200 frame) — 묶음 하나에 경계가 상한보다 많다.
    subscribe.anticipation.milliseconds = 25.0;
    harness.Push(subscribe);
    harness.Run();
    uint32 first = 0;
    for (const BeatEventRecord& record : harness.events) {
        first += record.metronome ? 1u : 0u;
    }

    CHECK(first == MaxBeatEventsPerBatch);
    CHECK(harness.scheduler.DeferredEvents() > 0);
    const uint64 lastOfFirst = harness.events[harness.events.Size() - 1].tick.mixFrame;
    harness.Run();
    CHECK(harness.events.Size() > 0 && harness.events[0].tick.mixFrame == lastOfFirst + 1);
}

// 일정 기준 여유: 콜백 1024 frame이면 ceil(1024/256) + 1 = 5블록이고, lateCommands가 늘면 한 블록
// 오른다.
TEST(EngineAudio_BeatSchedulerLeadFromCallback) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.callbackFrames = 1024;
    harness.Run();
    CHECK(harness.scheduler.SchedulingFrame() == 5 * Block);
    harness.lateCommands = 1;
    harness.Run();
    CHECK(harness.scheduler.SchedulingFrame() == Step + 6 * Block);
}

// 같은 기한이면 시계를 바꾸는 명령이 먼저 확정된다(나중에 등록했어도).
TEST(EngineAudio_BeatSchedulerAlteringFirst) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    BeatControlCommand notify = harness.Quantized(ClockA, CommandA, BeatQuantizedKind::Notify,
                                                  audio::BeatQuantization::Bar);
    harness.Push(notify);
    BeatControlCommand tempo = harness.Quantized(ClockA, CommandB, BeatQuantizedKind::TempoChange,
                                                 audio::BeatQuantization::Bar);
    tempo.tempo = audio::BeatTempo::Bpm(60.0);
    harness.Push(tempo);
    harness.Run();
    harness.RunUntil(CommandA, BeatCommandEventKind::AboutToStart);
    usize tempoIndex = harness.log.Size();
    usize notifyIndex = harness.log.Size();
    for (usize index = 0; index < harness.log.Size(); ++index) {
        const BeatEventRecord& record = harness.log[index];
        if (!record.metronome && record.command.kind == BeatCommandEventKind::AboutToStart) {
            tempoIndex = record.command.command == CommandB ? index : tempoIndex;
            notifyIndex = record.command.command == CommandA ? index : notifyIndex;
        }
    }

    CHECK(tempoIndex < notifyIndex);
}

// 박자표 변경: 지금 bar는 옛 길이로 끝나고(96512) 다음 bar부터 3/4다. 새 구간 시작의 downbeat가
// 메트로놈에서 빠지지 않고, 그다음 bar는 24 tick 뒤다.
TEST(EngineAudio_BeatSchedulerSignatureChange) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    BeatControlCommand subscribe = harness.Simple(BeatControlCommandType::Subscribe, ClockA);
    subscribe.subscription = BeatSubscriptionId{0, 1};
    subscribe.durationMask = 1u << static_cast<uint32>(audio::BeatQuantization::Bar);
    harness.Push(subscribe);
    harness.Run();
    BeatControlCommand signature = harness.Simple(BeatControlCommandType::SetSignature, ClockA);
    signature.signature.beats = 3;
    harness.Push(signature);
    BeatControlCommand notify = harness.Quantized(ClockA, CommandA, BeatQuantizedKind::Notify,
                                                  audio::BeatQuantization::Bar);
    notify.boundary.reference = audio::BeatReference::CurrentTimeRelative;
    notify.boundary.multiplier = 2.0f;
    harness.Push(notify);
    harness.RunUntil(CommandA, BeatCommandEventKind::Started);
    const uint64 newBar = 24 * FramesPerTick120;
    bool sawSwitch = false;
    bool sawNext = false;
    for (const BeatEventRecord& record : harness.log) {
        if (!record.metronome || record.tick.revoked) {
            continue;
        }

        sawSwitch =
            sawSwitch || (record.tick.mixFrame == Lead + Bar120 &&
                          record.tick.transport.bars == 2 && record.tick.transport.beat == 1);
        sawNext = sawNext || (record.tick.mixFrame == Lead + Bar120 + newBar &&
                              record.tick.transport.bars == 3);
    }

    CHECK(sawSwitch && sawNext);
    uint64 frame = 0;
    // bar 2개 뒤(지금부터): 96512(4/4 끝) 다음 3/4 bar = 96512 + 72000.
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Started, frame) &&
          frame == Lead + Bar120 + newBar);
}

// 상한 끊기에서 다른 길이의 경계를 잃지 않는다(1/32 + 1/16 — 1/16 경계가 2 frame마다 빠짐없이).
TEST(EngineAudio_BeatSchedulerBudgetKeepsAllDurations) {
    SystemAllocator allocator;
    Harness harness(allocator);
    BeatControlCommand create = harness.Create(ClockA);
    create.tempo = audio::BeatTempo::Frames(1.0);
    harness.Push(create);
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    BeatControlCommand subscribe = harness.Simple(BeatControlCommandType::Subscribe, ClockA);
    subscribe.subscription = BeatSubscriptionId{0, 1};
    subscribe.durationMask =
        (1u << static_cast<uint32>(audio::BeatQuantization::ThirtySecondNote)) |
        (1u << static_cast<uint32>(audio::BeatQuantization::SixteenthNote));
    subscribe.anticipation.milliseconds = 25.0;
    harness.Push(subscribe);
    for (uint32 step = 0; step < 4; ++step) {
        harness.Run();
    }

    uint64 previous = 0;
    bool first = true;
    bool contiguous = true;
    uint32 sixteenths = 0;
    for (const BeatEventRecord& record : harness.log) {
        if (!record.metronome || record.tick.duration != audio::BeatQuantization::SixteenthNote) {
            continue;
        }

        contiguous = contiguous && (first || record.tick.mixFrame == previous + 2);
        previous = record.tick.mixFrame;
        first = false;
        ++sixteenths;
    }

    CHECK(contiguous && sixteenths > MaxBeatEventsPerBatch / 3);
}

// 확정됐지만 아직 오지 않은 tempo 변경은 일시정지 때 대기로 되돌아가고(Rescheduled Paused), 그동안
// tempo는 옛 값이며, 재개 뒤 다시 확정된다.
TEST(EngineAudio_BeatSchedulerPauseUncommits) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    BeatControlCommand tempo = harness.Quantized(ClockA, CommandA, BeatQuantizedKind::TempoChange,
                                                 audio::BeatQuantization::Beat);
    tempo.boundary.reference = audio::BeatReference::CurrentTimeRelative;
    tempo.tempo = audio::BeatTempo::Bpm(60.0);
    harness.Push(tempo);
    harness.Run();
    // 큰 묶음 간격 하나로 확정 여유를 늘린다(기한 훨씬 전에 확정되도록 — 그 뒤 일시정지가 효과 앞).
    harness.Run(4000);
    harness.RunUntil(CommandA, BeatCommandEventKind::AboutToStart);
    harness.scenePaused = true;
    harness.Run();
    uint64 frame = 0;
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Rescheduled, frame));
    CHECK(harness.snapshots[0].info.beatsPerMinute > 119.9);
    for (uint32 step = 0; step < 5; ++step) {
        harness.Run();
    }

    harness.scenePaused = false;
    harness.RunUntil(CommandA, BeatCommandEventKind::Started);
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Started, frame) && frame > Lead + Beat120);
    harness.Run();
    CHECK(harness.snapshots[0].info.beatsPerMinute < 60.1);
}

// CurrentTimeRelative × 4 beat는 일시정지 동안 남은 tick을 얼린다(재개 뒤 남은 만큼만 기다림).
TEST(EngineAudio_BeatSchedulerCurrentTimeFreezes) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    BeatControlCommand notify = harness.Quantized(ClockA, CommandA, BeatQuantizedKind::Notify,
                                                  audio::BeatQuantization::Beat);
    notify.boundary.reference = audio::BeatReference::CurrentTimeRelative;
    notify.boundary.multiplier = 4.0f;
    harness.Push(notify);
    harness.Run();
    for (uint32 step = 0; step < 40; ++step) {
        harness.Run();
    }

    harness.scenePaused = true;
    harness.Run();
    const uint64 pausedAt = harness.completed - Step + Lead;
    for (uint32 step = 0; step < 10; ++step) {
        harness.Run();
    }

    harness.scenePaused = false;
    harness.Run();
    const uint64 resumedAt = harness.completed - Step + Lead;
    harness.RunUntil(CommandA, BeatCommandEventKind::Started);
    uint64 frame = 0;
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Started, frame));
    CHECK(frame == Lead + 4 * Beat120 + (resumedAt - pausedAt));
}

// scene 일시정지는 선행 통지로 이미 알린 경계를 무효로 한다(afterMixFrame = 일시정지 frame).
TEST(EngineAudio_BeatSchedulerScenePauseRevokes) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    BeatControlCommand subscribe = harness.Simple(BeatControlCommandType::Subscribe, ClockA);
    subscribe.subscription = BeatSubscriptionId{0, 1};
    subscribe.durationMask = 1u << static_cast<uint32>(audio::BeatQuantization::Beat);
    subscribe.anticipation.note = audio::BeatQuantization::Bar;
    harness.Push(subscribe);
    harness.Run();
    harness.scenePaused = true;
    harness.Run();
    const uint64 pausedAt = harness.completed - Step + Lead;
    bool revoked = false;
    for (const BeatEventRecord& record : harness.log) {
        revoked = revoked || (record.metronome && record.tick.revoked &&
                              record.tick.afterMixFrame == pausedAt);
    }

    CHECK(revoked);
}

// 다른 시계 시작은 frame 정밀도다: B의 첫 beat가 A의 bar 경계 frame과 같다. 일시정지된 시계는
// 재개한다.
TEST(EngineAudio_BeatSchedulerStartOther) {
    SystemAllocator allocator;
    Harness harness(allocator);
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Create(ClockB));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    BeatControlCommand subscribe = harness.Simple(BeatControlCommandType::Subscribe, ClockB);
    subscribe.subscription = BeatSubscriptionId{0, 1};
    subscribe.durationMask = 1u << static_cast<uint32>(audio::BeatQuantization::Beat);
    harness.Push(subscribe);
    BeatControlCommand start = harness.Quantized(ClockA, CommandA, BeatQuantizedKind::StartOther,
                                                 audio::BeatQuantization::Bar);
    start.other = ClockB;
    harness.Push(start);
    harness.Run();
    harness.RunUntil(CommandA, BeatCommandEventKind::Started);
    harness.Run();
    uint64 firstBeat = 0;
    for (const BeatEventRecord& record : harness.log) {
        if (record.metronome && !record.tick.revoked && record.tick.clock == ClockB) {
            firstBeat = record.tick.mixFrame;
            break;
        }
    }

    CHECK(firstBeat == Lead + Bar120);
    CHECK(harness.snapshots[1].info.state == BeatClockRunState::Running);
}

// 박자 재생 확정 결정: 준비 안 됨은 다음 경계로 미루고(Rescheduled NotReady — 새 기한), 시작은
// AboutToStart·Started, 끝남은 Canceled, 시계 정지(cancel)는 대기 재생을 hook으로 취소한다.
TEST(EngineAudio_BeatSchedulerPlayDecisions) {
    struct Hook {
        BeatPlayDecision next = BeatPlayDecision::RescheduleNotReady;
        uint32 commits = 0;
        uint32 canceled = 0;
        uint64 lastFrame = 0;
    };

    SystemAllocator allocator;
    Harness harness(allocator);
    Hook hook;
    BeatPlayHooks hooks;
    hooks.context = &hook;
    hooks.commit = [](void* context, uint32, uint64 frame, uint64) noexcept {
        Hook& self = *static_cast<Hook*>(context);
        ++self.commits;
        self.lastFrame = frame;
        return self.next;
    };
    hooks.cancel = [](void* context, uint32) noexcept { ++static_cast<Hook*>(context)->canceled; };
    harness.Push(harness.Create(ClockA));
    harness.Push(harness.Simple(BeatControlCommandType::Start, ClockA));
    audio::BeatBoundary bar;
    bar.quantization = audio::BeatQuantization::Bar;
    bar.fireOnClockStart = false;
    harness.RunHooked(hooks, true, 7, CommandA, ClockA, bar);
    uint64 frame = 0;
    for (uint32 step = 0; step < MaxSteps && hook.commits == 0; ++step) {
        harness.RunHooked(hooks);
    }

    CHECK(hook.lastFrame == Lead + Bar120);
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Rescheduled, frame) &&
          frame == Lead + 2 * Bar120);
    CHECK(harness.scheduler.Reschedules() == 1);
    hook.next = BeatPlayDecision::Started;
    for (uint32 step = 0;
         step < MaxSteps && !harness.Find(CommandA, BeatCommandEventKind::Started, frame); ++step) {
        harness.RunHooked(hooks);
    }

    CHECK(harness.Find(CommandA, BeatCommandEventKind::AboutToStart, frame) &&
          frame == Lead + 2 * Bar120);
    CHECK(harness.Find(CommandA, BeatCommandEventKind::Started, frame));

    // 끝남 → Canceled.
    hook.next = BeatPlayDecision::Ended;
    harness.RunHooked(hooks, true, 8, CommandB, ClockA, bar);
    for (uint32 step = 0;
         step < MaxSteps && !harness.Find(CommandB, BeatCommandEventKind::Canceled, frame);
         ++step) {
        harness.RunHooked(hooks);
    }

    CHECK(harness.Find(CommandB, BeatCommandEventKind::Canceled, frame));

    // 시계 정지(cancel)는 대기 재생을 hook으로 취소한다.
    // (확정돼도 대기에 남도록 미룸을 돌려준다.)
    hook.next = BeatPlayDecision::RescheduleNotReady;
    const BeatCommandId third{2, 1};
    harness.RunHooked(hooks, true, 9, third, ClockA, bar);
    BeatControlCommand stop = harness.Simple(BeatControlCommandType::Stop, ClockA);
    stop.cancelPending = true;
    harness.Push(stop);
    harness.RunHooked(hooks);
    CHECK(hook.canceled == 1);
    CHECK(harness.Find(third, BeatCommandEventKind::Canceled, frame));
}

} // namespace audio_beat_scheduler_tests_file
