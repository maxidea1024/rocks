#include "AudioBeatScheduler.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::engine_audio_detail {

namespace {

inline constexpr LogCategory LogAudioBeat{"Audio.Beat"};

// tempo 표시(BPM = 7.5 × rate / FramesPerTick — UE 식의 역)와 ms 환산이다.
constexpr double BeatBpmNumerator = 7.5;
constexpr double BeatMillisecondsPerSecondValue = 1000.0;
constexpr uint64 BeatNoFrame = NumericLimits<uint64>::Max();

bool IsClockAltering(BeatQuantizedKind kind) noexcept {
    return kind == BeatQuantizedKind::TempoChange || kind == BeatQuantizedKind::TransportReset ||
           kind == BeatQuantizedKind::StartOther;
}

// 박자표 구간 기준 tick 비교 허용 오차다(BeatClockMath의 격자 오차와 같은 크기).
constexpr double BeatSectionEpsilon = 1e-9;

bool IsHold(double framesPerTick) noexcept {
    return !(framesPerTick > 0.0);
}

} // namespace

BeatScheduler::BeatScheduler(Allocator& allocator) noexcept : pending_(allocator) {
}

void BeatScheduler::Initialize(uint32 sampleRate) noexcept {
    sampleRate_ = sampleRate;
    for (Clock& clock : clocks_) {
        clock = Clock{};
    }

    for (Subscription& subscription : subscriptions_) {
        subscription = Subscription{};
    }

    pending_.Clear();
    (void)pending_.TryResize(MaxBeatCommands);
    for (Pending& pending : pending_) {
        pending = Pending{};
    }

    sequence_ = 0;
    schedulingFrame_ = 0;
    commitHorizon_ = 0;
    haveLastCompleted_ = false;
    intervalCursor_ = 0;
    for (uint64& interval : intervals_) {
        interval = 0;
    }

    extraLeadBlocks_ = 0;
    lastLateCommands_ = 0;
    deferredEvents_ = 0;
    droppedEvents_ = 0;
}

uint32 BeatScheduler::PendingCount() const noexcept {
    uint32 count = 0;
    for (const Pending& pending : pending_) {
        count += pending.live ? 1u : 0u;
    }

    return count;
}

BeatScheduler::Clock* BeatScheduler::FindClock(BeatClockId id) noexcept {
    if (id.slot >= MaxBeatClocks || !clocks_[id.slot].live ||
        clocks_[id.slot].generation != id.generation) {
        return nullptr;
    }

    return &clocks_[id.slot];
}

uint32 BeatScheduler::SlotOf(const Clock& clock) const noexcept {
    return static_cast<uint32>(&clock - clocks_);
}

void BeatScheduler::Push(Array<BeatEventRecord>& events, const BeatEventRecord& record) noexcept {
    // 묶음 배열은 미리 잡은 용량 안에서 쓴다. 넘으면 잃은 수를 센다(조용히 잃지 않게 한 번 경고).
    if (events.Size() == events.Capacity() || !events.TryPushBack(record)) {
        if (droppedEvents_++ == 0) {
            Log::Warning(LogAudioBeat, "Beat clock events exceeded the batch capacity {Capacity}",
                         events.Capacity());
        }
    }
}

void BeatScheduler::PushCommandEvent(Array<BeatEventRecord>& events, const Pending& pending,
                                     BeatCommandEventKind kind, uint64 mixFrame,
                                     BeatRescheduleReason reason) noexcept {
    BeatEventRecord record;
    record.command.command = pending.id;
    record.command.clock = BeatClockId{pending.clock, clocks_[pending.clock].generation};
    record.command.kind = kind;
    record.command.reason = reason;
    record.command.mixFrame = mixFrame;
    record.command.late = pending.late;
    Push(events, record);
}

// --- 시간축 ---

uint32 BeatScheduler::SegmentIndexAt(const Clock& clock, uint64 frame) const noexcept {
    uint32 index = 0;
    for (uint32 segment = 1; segment < clock.segmentCount; ++segment) {
        if (clock.segments[segment].startFrame <= frame) {
            index = segment;
        }
    }

    return index;
}

const BeatScheduler::Section& BeatScheduler::SectionAt(const Clock& clock,
                                                       uint64 frame) const noexcept {
    uint32 index = 0;
    for (uint32 section = 1; section < clock.sectionCount; ++section) {
        if (clock.sections[section].startFrame <= frame) {
            index = section;
        }
    }

    return clock.sections[index];
}

double BeatScheduler::TicksAt(const Clock& clock, uint64 frame) const noexcept {
    if (clock.segmentCount == 0) {
        return 0.0;
    }

    const Segment& segment = clock.segments[SegmentIndexAt(clock, frame)];
    if (IsHold(segment.framesPerTick) || frame <= segment.startFrame) {
        return segment.startTicks;
    }

    return audio::BeatTicksAtFrame(
        audio::BeatTempoSegment{segment.startFrame, segment.startTicks, segment.framesPerTick},
        frame);
}

uint64 BeatScheduler::ElapsedAt(const Clock& clock, uint64 frame) const noexcept {
    if (clock.segmentCount == 0) {
        return 0;
    }

    const Segment& segment = clock.segments[SegmentIndexAt(clock, frame)];
    if (IsHold(segment.framesPerTick) || frame <= segment.startFrame) {
        return segment.elapsedFrames;
    }

    return segment.elapsedFrames + (frame - segment.startFrame);
}

double BeatScheduler::FramesPerTickAt(const Clock& clock, uint64 frame) const noexcept {
    double framesPerTick = clock.restFramesPerTick;
    for (uint32 index = 0; index < clock.segmentCount; ++index) {
        const Segment& segment = clock.segments[index];
        if (segment.startFrame <= frame && !IsHold(segment.framesPerTick)) {
            framesPerTick = segment.framesPerTick;
        }
    }

    return framesPerTick;
}

void BeatScheduler::InsertSegment(Clock& clock, const Segment& segment) noexcept {
    // 뒤 구간을 잠시 빼 두고 새 구간을 붙인 뒤 다시 잇는다(시작 tick·누계를 새 시간축으로).
    Segment later[MaxBeatTempoSegments];
    uint32 laterCount = 0;
    uint32 kept = 0;
    for (uint32 index = 0; index < clock.segmentCount; ++index) {
        const Segment& existing = clock.segments[index];
        if (existing.startFrame < segment.startFrame) {
            clock.segments[kept++] = existing;
        } else if (existing.startFrame > segment.startFrame) {
            later[laterCount++] = existing;
        }
    }

    clock.segmentCount = kept;
    const auto append = [&clock](const Segment& next) noexcept {
        if (clock.segmentCount == MaxBeatTempoSegments) {
            // 가장 오래된(지난) 구간을 버린다.
            for (uint32 index = 1; index < clock.segmentCount; ++index) {
                clock.segments[index - 1] = clock.segments[index];
            }

            --clock.segmentCount;
        }

        clock.segments[clock.segmentCount++] = next;
    };

    append(segment);
    for (uint32 index = 0; index < laterCount; ++index) {
        Segment next = later[index];
        if (!next.transportStart) {
            next.startTicks = TicksAt(clock, next.startFrame);
        }

        next.elapsedFrames = ElapsedAt(clock, next.startFrame);
        append(next);
    }
}

void BeatScheduler::InsertSection(Clock& clock, const Section& section) noexcept {
    uint32 kept = 0;
    for (uint32 index = 0; index < clock.sectionCount; ++index) {
        if (clock.sections[index].startFrame < section.startFrame) {
            clock.sections[kept++] = clock.sections[index];
        }
    }

    if (kept == MaxBeatSignatureSections) {
        for (uint32 index = 1; index < kept; ++index) {
            clock.sections[index - 1] = clock.sections[index];
        }

        --kept;
    }

    clock.sections[kept++] = section;
    clock.sectionCount = kept;
}

bool BeatScheduler::NextBoundary(const Clock& clock, const audio::BeatBoundary& boundary,
                                 uint64 fromFrame, uint64& out) const noexcept {
    if (clock.state != BeatClockRunState::Running || clock.segmentCount == 0) {
        return false;
    }

    // 경계는 tick 영역에서 센다(tempo 구간은 tick 흐름을 바꾸지 않으므로 tick → frame 변환만 한다).
    // 박자표 구간 시작은 경계 하나로 세고 남은 multiplier를 새 박자표로 잇는다. transport 재설정
    // frame을 넘으면 그 frame에서 transport 0 규칙으로 다시 센다. 첫 구간 앞(미래 시작)이면 그
    // 시작에서 찾는다.
    uint64 from =
        fromFrame < clock.segments[0].startFrame ? clock.segments[0].startFrame : fromFrame;
    audio::BeatBoundary remaining = boundary;
    for (uint32 attempt = 0; attempt <= MaxBeatTempoSegments + MaxBeatSignatureSections;
         ++attempt) {
        uint32 index = SegmentIndexAt(clock, from);
        // 멈춤 구간이면 다음 실행 구간 시작에서 찾는다.
        while (index < clock.segmentCount && IsHold(clock.segments[index].framesPerTick)) {
            ++index;
        }

        if (index == clock.segmentCount) {
            return false;
        }

        const Segment& segment = clock.segments[index];
        from = from < segment.startFrame ? segment.startFrame : from;
        const bool transportZero = segment.transportStart && from == segment.startFrame;
        const double ticks = TicksAt(clock, from);
        // 반 frame 앞에서 찾아 from으로 반올림되는 경계를 포함한다.
        const double search = transportZero ? ticks : ticks - 0.5 / segment.framesPerTick;

        // 이 transport 안의 다음 박자표 구간(기준 tick)과 다음 transport 재설정 frame이 경계다.
        uint64 resetFrame = BeatNoFrame;
        for (uint32 other = index + 1; other < clock.segmentCount; ++other) {
            if (clock.segments[other].transportStart && clock.segments[other].startFrame > from) {
                resetFrame = clock.segments[other].startFrame;
                break;
            }
        }

        const Section& section = SectionAt(clock, from);
        const Section* nextSection = nullptr;
        for (uint32 other = 0; other < clock.sectionCount; ++other) {
            const Section& candidate = clock.sections[other];
            if (candidate.startFrame > from && candidate.startFrame < resetFrame &&
                (nextSection == nullptr || candidate.startFrame < nextSection->startFrame)) {
                nextSection = &candidate;
            }
        }

        const double target =
            audio::NextBoundaryTicks(section.info, remaining, search, transportZero);
        if (nextSection != nullptr &&
            target >= nextSection->info.anchorTicks - BeatSectionEpsilon) {
            // 박자표 구간을 넘는다: 새 박자표에서 기준점(bar 시작)을 첫 격자점으로 포함해 다시
            // 센다. CurrentTimeRelative는 옛 박자표에서 기준점 앞까지 지난 경계 수만큼 multiplier를
            // 줄인다 (BarRelative·TransportRelative는 위치가 절대라 그대로).
            if (remaining.reference == audio::BeatReference::CurrentTimeRelative) {
                audio::BeatBoundary single = remaining;
                single.multiplier = 1.0f;
                double cursor = search;
                bool zero = transportZero;
                float passed = 0.0f;
                for (float step = 0.0f; step + 1.0f < remaining.multiplier; step += 1.0f) {
                    const double point =
                        audio::NextBoundaryTicks(section.info, single, cursor, zero);
                    if (point >= nextSection->info.anchorTicks - BeatSectionEpsilon) {
                        break;
                    }

                    passed += 1.0f;
                    cursor = point;
                    zero = false;
                }

                remaining.multiplier -= passed;
            }

            remaining.fireOnClockStart = false;
            from = nextSection->startFrame;
            continue;
        }

        uint64 frame = 0;
        if (!FrameAtTicks(clock, target, from, frame)) {
            return false;
        }

        if (frame >= resetFrame) {
            // transport 재설정을 넘는다: 그 frame에서 다시 센다.
            from = resetFrame;
            continue;
        }

        out = frame;
        return true;
    }

    return false;
}

bool BeatScheduler::FrameAtTicks(const Clock& clock, double ticks, uint64 fromFrame,
                                 uint64& out) const noexcept {
    if (clock.segmentCount == 0) {
        return false;
    }

    for (uint32 index = SegmentIndexAt(clock, fromFrame); index < clock.segmentCount; ++index) {
        const Segment& segment = clock.segments[index];
        if (IsHold(segment.framesPerTick)) {
            continue;
        }

        const uint64 limit =
            index + 1 < clock.segmentCount ? clock.segments[index + 1].startFrame : BeatNoFrame;
        const uint64 frame = audio::BeatFrameAtTicks(
            audio::BeatTempoSegment{segment.startFrame, segment.startTicks, segment.framesPerTick},
            ticks);
        if (frame < limit) {
            out = frame < fromFrame ? fromFrame : frame;
            return true;
        }
    }

    return false;
}

audio::BeatTransport BeatScheduler::TransportAt(const Clock& clock, uint64 frame) const noexcept {
    if (clock.sectionCount == 0 || clock.state == BeatClockRunState::Stopped) {
        return audio::BeatTransport{};
    }

    return audio::BeatTransportAt(SectionAt(clock, frame).info, TicksAt(clock, frame));
}

uint64 BeatScheduler::AnticipationFrames(const Clock& clock,
                                         const BeatOffset& offset) const noexcept {
    double frames = 0.0;
    if (offset.milliseconds > 0.0) {
        frames +=
            offset.milliseconds * static_cast<double>(sampleRate_) / BeatMillisecondsPerSecondValue;
    }

    if (offset.note != audio::BeatQuantization::None && clock.sectionCount != 0) {
        const float multiplier = offset.noteMultiplier > 0.0f ? offset.noteMultiplier : 0.0f;
        frames +=
            audio::BeatQuantizationTicks(SectionAt(clock, schedulingFrame_).info, offset.note) *
            static_cast<double>(multiplier) * FramesPerTickAt(clock, schedulingFrame_);
    }

    return frames > 0.0 ? static_cast<uint64>(frames) : 0;
}

// --- 무효화 ---

void BeatScheduler::Revoke(uint32 slot, uint64 afterFrame) noexcept {
    for (Subscription& subscription : subscriptions_) {
        if (!subscription.live || subscription.clock != slot || subscription.marker <= afterFrame) {
            continue;
        }

        subscription.revokeAfter =
            subscription.revokePending && subscription.revokeAfter < afterFrame
                ? subscription.revokeAfter
                : afterFrame;
        subscription.revokePending = true;
        subscription.marker = afterFrame;
    }
}

void BeatScheduler::EmitRevocations(Array<BeatEventRecord>& events) noexcept {
    for (Subscription& subscription : subscriptions_) {
        if (!subscription.live || !subscription.revokePending) {
            continue;
        }

        BeatEventRecord record;
        record.metronome = true;
        record.tick.subscription = subscription.id;
        record.tick.clock = BeatClockId{subscription.clock, clocks_[subscription.clock].generation};
        record.tick.revoked = true;
        record.tick.afterMixFrame = subscription.revokeAfter;
        Push(events, record);
        subscription.revokePending = false;
    }
}

// --- 시계 상태 ---

void BeatScheduler::StartClock(Clock& clock, uint64 frame) noexcept {
    clock.state = BeatClockRunState::Running;
    const double framesPerTick = clock.restFramesPerTick;
    clock.segmentCount = 1;
    clock.segments[0] = Segment{frame, 0.0, framesPerTick, true, 0};
    const audio::BeatTimeSignature signature =
        clock.deferredSection     ? clock.deferred.signature
        : clock.sectionCount != 0 ? clock.sections[clock.sectionCount - 1].signature
                                  : audio::BeatTimeSignature{};
    clock.deferredSection = false;
    clock.sectionCount = 1;
    clock.sections[0] = Section{};
    clock.sections[0].startFrame = frame;
    clock.sections[0].signature = signature;
    (void)audio::BuildBeatSignature(signature, clock.sections[0].info);
    ++clock.transportEpoch;
    const uint32 slot = SlotOf(clock);
    for (Subscription& subscription : subscriptions_) {
        if (subscription.live && subscription.clock == slot) {
            subscription.marker = frame > 0 ? frame - 1 : 0;
        }
    }
}

void BeatScheduler::UncommitFuture(uint32 slot, uint64 frame, bool cancel,
                                   Array<BeatEventRecord>& events) noexcept {
    // 확정됐지만 아직 오지 않은(frame 뒤) 명령은 대기로 되돌린다(재개 뒤 다시 계산 — Rescheduled
    // Paused) 또는 Canceled다. 그 효과 구간은 부르는 쪽이 시간축에서 걷어 낸다.
    for (Pending& pending : pending_) {
        if (!pending.live || pending.clock != slot || !pending.committed ||
            pending.effectiveFrame <= frame) {
            continue;
        }

        // 재생은 이미 믹서에 넘겼다(일시정지는 재생 기록의 일시정지가 맡는다).
        if (pending.kind == BeatQuantizedKind::Play) {
            continue;
        }

        if (cancel) {
            CancelPending(pending, events, frame);
            continue;
        }

        pending.committed = false;
        pending.late = false;
        pending.deadlineValid = false;
        PushCommandEvent(events, pending, BeatCommandEventKind::Rescheduled, frame,
                         BeatRescheduleReason::Paused);
    }
}

void BeatScheduler::PauseClock(Clock& clock, uint64 frame,
                               Array<BeatEventRecord>& events) noexcept {
    if (clock.state != BeatClockRunState::Running || clock.segmentCount == 0) {
        return;
    }

    const uint32 slot = SlotOf(clock);
    Revoke(slot, frame);
    UncommitFuture(slot, frame, false, events);
    // 그 뒤 구간(확정된 미래 효과)을 걷어 내고 멈춤 구간을 연다.
    uint32 kept = 0;
    for (uint32 index = 0; index < clock.segmentCount; ++index) {
        if (clock.segments[index].startFrame <= frame) {
            clock.segments[kept++] = clock.segments[index];
        }
    }

    clock.segmentCount = kept;
    uint32 keptSections = 0;
    for (uint32 index = 0; index < clock.sectionCount; ++index) {
        if (clock.sections[index].startFrame <= frame || keptSections == 0) {
            clock.sections[keptSections++] = clock.sections[index];
        }
    }

    clock.sectionCount = keptSections;
    clock.restFramesPerTick = FramesPerTickAt(clock, frame);
    InsertSegment(clock,
                  Segment{frame, TicksAt(clock, frame), 0.0, false, ElapsedAt(clock, frame)});
    clock.state = BeatClockRunState::Paused;
    RecomputeDeadlines(slot);
}

void BeatScheduler::ResumeClock(Clock& clock, uint64 frame) noexcept {
    if (clock.state != BeatClockRunState::Paused) {
        return;
    }

    const double ticks = TicksAt(clock, frame);
    InsertSegment(clock,
                  Segment{frame, ticks, clock.restFramesPerTick, false, ElapsedAt(clock, frame)});
    clock.state = BeatClockRunState::Running;
    if (clock.deferredSection) {
        // 일시정지 중 바꾼 박자표: 기준 tick(다음 bar 시작)이 닿는 frame에 연다.
        uint64 start = frame;
        (void)FrameAtTicks(clock, clock.deferred.info.anchorTicks, frame, start);
        clock.deferred.startFrame = start;
        InsertSection(clock, clock.deferred);
        clock.deferredSection = false;
    }

    const uint32 slot = SlotOf(clock);
    for (Subscription& subscription : subscriptions_) {
        if (subscription.live && subscription.clock == slot && subscription.marker + 1 < frame) {
            subscription.marker = frame - 1;
        }
    }

    RecomputeDeadlines(slot);
}

void BeatScheduler::StopClock(uint32 slot, bool cancelPending,
                              Array<BeatEventRecord>& events) noexcept {
    Clock& clock = clocks_[slot];
    Revoke(slot, schedulingFrame_ > 0 ? schedulingFrame_ - 1 : 0);
    if (clock.segmentCount != 0) {
        clock.restFramesPerTick = FramesPerTickAt(clock, schedulingFrame_);
    }

    UncommitFuture(slot, schedulingFrame_ > 0 ? schedulingFrame_ - 1 : 0, cancelPending, events);
    clock.state = BeatClockRunState::Stopped;
    clock.segmentCount = 0;
    clock.userPaused = false;
    for (Pending& pending : pending_) {
        if (!pending.live || pending.clock != slot || pending.committed) {
            continue;
        }

        if (cancelPending) {
            CancelPending(pending, events, schedulingFrame_);
        } else {
            pending.hasTarget = false;
            if (pending.boundary.quantization != audio::BeatQuantization::None) {
                pending.deadlineValid = false;
            }
        }
    }
}

void BeatScheduler::DestroyClock(uint32 slot, Array<BeatEventRecord>& events) noexcept {
    for (Pending& pending : pending_) {
        if (pending.live && pending.clock == slot) {
            CancelPending(pending, events, schedulingFrame_);
        }
    }

    for (Subscription& subscription : subscriptions_) {
        if (subscription.live && subscription.clock == slot) {
            subscription = Subscription{};
        }
    }

    clocks_[slot] = Clock{};
}

void BeatScheduler::ApplySignature(uint32 slot,
                                   const audio::BeatTimeSignature& signature) noexcept {
    Clock& clock = clocks_[slot];
    Section section;
    section.signature = signature;
    if (!audio::BuildBeatSignature(signature, section.info)) {
        return;
    }

    if (clock.state == BeatClockRunState::Stopped || clock.sectionCount == 0) {
        // 정지: 다음 Start가 이 박자표로 연다.
        clock.sections[0] = section;
        clock.sectionCount = 1;
        clock.deferredSection = false;
        return;
    }

    // 지금 bar는 옛 길이로 끝나고 다음 bar 시작부터 새 박자표다(3.52.2절). 기준 tick은 tick
    // 영역에서 정한다(일시정지 중이면 frame은 재개 때 정한다).
    const Section& current = SectionAt(clock, schedulingFrame_);
    audio::BeatBoundary bar;
    bar.quantization = audio::BeatQuantization::Bar;
    const double ticks = TicksAt(clock, schedulingFrame_);
    const double anchor = audio::NextBoundaryTicks(current.info, bar, ticks, false);
    section.info.anchorTicks = anchor;
    const audio::BeatTransport at = audio::BeatTransportAt(current.info, anchor);
    section.info.anchorBar = at.bars > 0 ? at.bars - 1 : 0;
    if (clock.state == BeatClockRunState::Paused) {
        clock.deferred = section;
        clock.deferredSection = true;
        return;
    }

    uint64 start = schedulingFrame_;
    (void)FrameAtTicks(clock, anchor, schedulingFrame_, start);
    section.startFrame = start;
    InsertSection(clock, section);
    Revoke(slot, start);
    RecomputeDeadlines(slot);
}

void BeatScheduler::ApplyPauseState(uint32 slot, Array<BeatEventRecord>& events) noexcept {
    Clock& clock = clocks_[slot];
    const bool wantPaused = clock.userPaused || (clock.scenePaused && !clock.runWhilePaused);
    if (wantPaused && clock.state == BeatClockRunState::Running) {
        PauseClock(clock, schedulingFrame_, events);
    } else if (!wantPaused && clock.state == BeatClockRunState::Paused) {
        ResumeClock(clock, schedulingFrame_);
    }
}

void BeatScheduler::UpdateScenePause(const BeatFrameContext& frames,
                                     Array<BeatEventRecord>& events) noexcept {
    for (uint32 slot = 0; slot < MaxBeatClocks; ++slot) {
        Clock& clock = clocks_[slot];
        if (!clock.live) {
            continue;
        }

        clock.scenePaused =
            frames.isScenePaused != nullptr &&
            frames.isScenePaused(frames.sceneContext, clock.scene, clock.sceneEpoch);
        ApplyPauseState(slot, events);
    }
}

// --- 대기 기한 ---

void BeatScheduler::CancelPending(Pending& pending, Array<BeatEventRecord>& events,
                                  uint64 frame) noexcept {
    // 확정된(믹서에 넘긴) 재생은 시계가 사라져도 기한에 시작한다: 박자 명령은 Started로 끝낸다.
    if (pending.kind == BeatQuantizedKind::Play && pending.committed) {
        PushCommandEvent(events, pending, BeatCommandEventKind::Started, pending.effectiveFrame);
        pending = Pending{};
        return;
    }

    // 대기 재생이면 문맥에 알려 재생을 끝내게 한다(Stopped).
    if (pending.kind == BeatQuantizedKind::Play && hooks_.cancel != nullptr) {
        hooks_.cancel(hooks_.context, pending.playSlot);
    }

    PushCommandEvent(events, pending, BeatCommandEventKind::Canceled, frame);
    pending = Pending{};
}

void BeatScheduler::AssignDeadline(Pending& pending) noexcept {
    const Clock& clock = clocks_[pending.clock];
    // 미룬 재생은 그 기한 뒤에서 다시 찾는다.
    const uint64 from = pending.minFrom > schedulingFrame_ ? pending.minFrom : schedulingFrame_;
    if (pending.boundary.quantization == audio::BeatQuantization::None) {
        pending.deadlineValid = true;
        pending.deadline = pending.deadline > from ? pending.deadline : from;
        return;
    }

    // CurrentTimeRelative는 등록 때 정한 목표 tick을 잇는다(일시정지·tempo 변경에도 남은 tick이
    // 같다 — UE 카운트다운과 같은 뜻, transport 재설정이면 다시 센다).
    if (pending.boundary.reference == audio::BeatReference::CurrentTimeRelative &&
        pending.hasTarget && pending.targetEpoch == clock.transportEpoch &&
        clock.state == BeatClockRunState::Running) {
        uint64 frame = 0;
        if (FrameAtTicks(clock, pending.targetTicks, from, frame)) {
            pending.deadlineValid = true;
            pending.deadline = frame;
            return;
        }
    }

    // 그 밖은 바뀐 시계로 일정 기준 frame부터 같은 boundary의 다음 경계다(3.52.2절).
    uint64 deadline = 0;
    pending.deadlineValid = NextBoundary(clock, pending.boundary, from, deadline);
    pending.deadline = deadline;
    if (pending.deadlineValid &&
        pending.boundary.reference == audio::BeatReference::CurrentTimeRelative) {
        pending.hasTarget = true;
        pending.targetTicks = TicksAt(clock, deadline);
        pending.targetEpoch = clock.transportEpoch;
    }
}

void BeatScheduler::RecomputeDeadlines(uint32 slot) noexcept {
    for (Pending& pending : pending_) {
        if (pending.live && pending.clock == slot && !pending.committed) {
            // 시계가 바뀌면 미룬 하한을 지운다(새 tempo에서 더 이른 경계를 막지 않게).
            pending.minFrom = 0;
            AssignDeadline(pending);
        }
    }
}

// --- 명령 ---

void BeatScheduler::ApplyCommand(const BeatControlCommand& command,
                                 Array<BeatEventRecord>& events) noexcept {
    const uint32 slot = command.clock.slot;
    if (command.type == BeatControlCommandType::Create) {
        if (slot >= MaxBeatClocks) {
            return;
        }

        Clock& clock = clocks_[slot];
        clock = Clock{};
        clock.live = true;
        clock.generation = command.clock.generation;
        clock.scene = command.scene;
        clock.sceneEpoch = command.sceneEpoch;
        clock.runWhilePaused = command.runWhilePaused;
        clock.restFramesPerTick = audio::FramesPerTickOf(command.tempo, sampleRate_);
        clock.sectionCount = 1;
        clock.sections[0].signature = command.signature;
        (void)audio::BuildBeatSignature(command.signature, clock.sections[0].info);
        return;
    }

    if (command.type == BeatControlCommandType::Unsubscribe) {
        const uint32 index = command.subscription.slot;
        if (index < MaxBeatSubscriptions && subscriptions_[index].live &&
            subscriptions_[index].id.generation == command.subscription.generation) {
            subscriptions_[index] = Subscription{};
        }

        return;
    }

    Clock* clock = FindClock(command.clock);
    if (clock == nullptr) {
        // 같은 묶음에서 먼저 지운 시계다: quantized 명령은 등록 실패로 알린다.
        if (command.type == BeatControlCommandType::Quantized) {
            BeatEventRecord record;
            record.command.command = command.command;
            record.command.clock = command.clock;
            record.command.kind = BeatCommandEventKind::FailedToQueue;
            record.command.mixFrame = schedulingFrame_;
            Push(events, record);
        }

        return;
    }

    switch (command.type) {
    case BeatControlCommandType::Destroy:
        DestroyClock(slot, events);
        return;
    case BeatControlCommandType::Start:
        clock->userPaused = false;
        if (clock->state == BeatClockRunState::Stopped) {
            StartClock(*clock, schedulingFrame_);
            RecomputeDeadlines(slot);
        }

        // 일시정지 중이면(scene 일시정지 포함) 재개·멈춤을 지금 상태로 맞춘다.
        ApplyPauseState(slot, events);
        return;
    case BeatControlCommandType::Pause:
        clock->userPaused = true;
        ApplyPauseState(slot, events);
        return;
    case BeatControlCommandType::Resume:
        clock->userPaused = false;
        ApplyPauseState(slot, events);
        return;
    case BeatControlCommandType::Stop:
        StopClock(slot, command.cancelPending, events);
        return;
    case BeatControlCommandType::SetSignature:
        ApplySignature(slot, command.signature);
        return;
    case BeatControlCommandType::Subscribe: {
        const uint32 index = command.subscription.slot;
        if (index >= MaxBeatSubscriptions) {
            return;
        }

        Subscription& subscription = subscriptions_[index];
        subscription = Subscription{};
        subscription.live = true;
        subscription.id = command.subscription;
        subscription.clock = slot;
        subscription.durationMask = command.durationMask;
        subscription.anticipation = command.anticipation;
        subscription.marker = schedulingFrame_ > 0 ? schedulingFrame_ - 1 : 0;
        return;
    }
    case BeatControlCommandType::Quantized:
        (void)ApplyQuantized(command, *clock, events);
        return;
    case BeatControlCommandType::Create:
    case BeatControlCommandType::Unsubscribe:
        return;
    }
}

bool BeatScheduler::ApplyQuantized(const BeatControlCommand& command, Clock& clock,
                                   Array<BeatEventRecord>& events, uint32 playSlot) noexcept {
    const uint32 index = command.command.slot;
    if (index >= MaxBeatCommands) {
        return false;
    }

    const uint32 slot = SlotOf(clock);
    // 게임이 같은 칸을 이미 다시 썼다(scene 해제가 칸을 먼저 놓았다): 앞 명령을 취소한다(대기
    // 재생이면 hook이 재생을 끝낸다 — 영구히 남지 않게).
    if (pending_[index].live) {
        CancelPending(pending_[index], events, schedulingFrame_);
    }

    Pending& pending = pending_[index];
    pending = Pending{};
    pending.live = true;
    pending.id = command.command;
    pending.clock = slot;
    pending.kind = command.quantized;
    pending.boundary = command.boundary;
    pending.tempo = command.tempo;
    pending.other = command.other;
    pending.playSlot = playSlot;
    pending.sequence = ++sequence_;
    const bool immediate = command.boundary.quantization == audio::BeatQuantization::None;
    if (!immediate) {
        if (clock.state != BeatClockRunState::Running && command.boundary.cancelIfClockNotRunning) {
            PushCommandEvent(events, pending, BeatCommandEventKind::FailedToQueue,
                             schedulingFrame_);
            pending = Pending{};
            return false;
        }

        if (command.boundary.resetClockOnQueued) {
            StopClock(slot, false, events);
            StartClock(clock, schedulingFrame_);
            ApplyPauseState(slot, events);
            RecomputeDeadlines(slot);
        } else if (command.boundary.resumeClockOnQueued &&
                   clock.state != BeatClockRunState::Running) {
            clock.userPaused = false;
            if (clock.state == BeatClockRunState::Stopped) {
                StartClock(clock, schedulingFrame_);
            }

            ApplyPauseState(slot, events);
            RecomputeDeadlines(slot);
        }
    }

    PushCommandEvent(events, pending, BeatCommandEventKind::Queued, schedulingFrame_);
    AssignDeadline(pending);
    return true;
}

// --- 확정·시작 ---

void BeatScheduler::ApplyCommitted(Pending& pending, Array<BeatEventRecord>& events) noexcept {
    Clock& clock = clocks_[pending.clock];
    const uint64 at = pending.effectiveFrame;
    switch (pending.kind) {
    case BeatQuantizedKind::Notify:
    case BeatQuantizedKind::Play:
        break;
    case BeatQuantizedKind::TempoChange:
    case BeatQuantizedKind::TransportReset: {
        if (clock.state != BeatClockRunState::Running || clock.segmentCount == 0) {
            break;
        }

        const bool reset = pending.kind == BeatQuantizedKind::TransportReset;
        const Segment& current = clock.segments[SegmentIndexAt(clock, at)];
        const double framesPerTick =
            reset ? FramesPerTickAt(clock, at) : audio::FramesPerTickOf(pending.tempo, sampleRate_);
        Segment next;
        next.startFrame = at;
        next.startTicks = reset ? 0.0 : TicksAt(clock, at);
        next.framesPerTick = framesPerTick > 0.0 ? framesPerTick : FramesPerTickAt(clock, at);
        // 시작 frame에서 바로 바꾸면 그 frame의 transport 시작 표지를 잇는다.
        next.transportStart = reset || (current.transportStart && current.startFrame == at);
        next.elapsedFrames = reset ? 0 : ElapsedAt(clock, at);
        InsertSegment(clock, next);
        if (reset) {
            // transport가 0부터 다시 센다: 박자표 격자도 그 frame에서 다시 센다.
            Section section = SectionAt(clock, at);
            section.startFrame = at;
            section.info.anchorTicks = 0.0;
            section.info.anchorBar = 0;
            InsertSection(clock, section);
            ++clock.transportEpoch;
        }

        // tempo 변경은 그 frame의 경계가 그대로이고 뒤가 바뀐다. transport 재설정은 그 frame부터
        // 바뀐다. 재설정 뒤 대기 명령은 transport 0 규칙(fireOnClockStart면 그 frame)으로 다시
        // 센다(UE timestamp 0 창과 같다 — 3.52.2절).
        Revoke(pending.clock, reset && at > 0 ? at - 1 : at);
        RecomputeDeadlines(pending.clock);
        break;
    }
    case BeatQuantizedKind::StartOther: {
        Clock* other = FindClock(pending.other);
        if (other == nullptr) {
            // 시작할 시계가 없다: 효과 없이 끝났음을 알린다.
            pending.late = false;
            PushCommandEvent(events, pending, BeatCommandEventKind::Canceled, at);
            pending = Pending{};
            return;
        }

        // 정지면 경계 frame에 시작, 일시정지면 재개한다(UE IsClockRunning 거짓이면 Resume).
        if (other->state == BeatClockRunState::Stopped) {
            StartClock(*other, at);
            RecomputeDeadlines(pending.other.slot);
        } else if (other->state == BeatClockRunState::Paused) {
            other->userPaused = false;
            if (!(other->scenePaused && !other->runWhilePaused)) {
                ResumeClock(*other, at);
            }
        }

        break;
    }
    }

    pending.committed = true;
}

void BeatScheduler::CommitDue(Array<BeatEventRecord>& events) noexcept {
    // 기한 순으로, 같은 기한이면 시계를 바꾸는 명령 먼저, 그다음 등록 순으로 확정한다. 시계를
    // 바꾸는 확정이 다른 대기 기한을 다시 계산하므로 하나씩 고른다.
    for (uint32 round = 0; round < MaxBeatCommands; ++round) {
        Pending* best = nullptr;
        for (Pending& pending : pending_) {
            if (!pending.live || pending.committed || pending.held || !pending.deadlineValid ||
                pending.deadline > commitHorizon_) {
                continue;
            }

            const bool earlier = best == nullptr || pending.deadline < best->deadline;
            const bool sameDeadline = best != nullptr && pending.deadline == best->deadline;
            const bool alteringFirst =
                sameDeadline && IsClockAltering(pending.kind) && !IsClockAltering(best->kind);
            const bool sameKindEarlier =
                sameDeadline && IsClockAltering(pending.kind) == IsClockAltering(best->kind) &&
                pending.sequence < best->sequence;
            if (earlier || alteringFirst || sameKindEarlier) {
                best = &pending;
            }
        }

        if (best == nullptr) {
            return;
        }

        // 늦은 확정: 기한이 일정 기준 frame보다 앞이면 일정 기준 frame에 적용하고
        // 표시한다(3.52.2절).
        best->late = best->deadline < schedulingFrame_;
        best->effectiveFrame = best->late ? schedulingFrame_ : best->deadline;
        if (best->kind == BeatQuantizedKind::Play && hooks_.commit != nullptr) {
            const BeatPlayDecision decision =
                hooks_.commit(hooks_.context, best->playSlot, best->effectiveFrame, best->deadline);
            if (decision == BeatPlayDecision::Ended) {
                // 재생은 문맥이 끝냈다(재생 결과는 문맥이 냈다).
                best->late = false;
                PushCommandEvent(events, *best, BeatCommandEventKind::Canceled,
                                 best->effectiveFrame);
                *best = Pending{};
                continue;
            }

            if (decision != BeatPlayDecision::Started) {
                // 같은 boundary의 다음 경계로 미룬다(늦음은 일정 기준 frame 뒤, 그 밖은 이 기한
                // 뒤).
                const BeatRescheduleReason reason = decision == BeatPlayDecision::RescheduleNotReady
                                                        ? BeatRescheduleReason::NotReady
                                                    : decision == BeatPlayDecision::ReschedulePaused
                                                        ? BeatRescheduleReason::Paused
                                                        : BeatRescheduleReason::Late;
                best->minFrom = best->late ? schedulingFrame_ : best->deadline + 1;
                best->late = false;
                best->hasTarget = false;
                // CurrentTimeRelative는 길이 하나 뒤다(M개를 다시 세지 않는다).
                if (best->boundary.reference == audio::BeatReference::CurrentTimeRelative) {
                    best->boundary.multiplier = 1.0f;
                }

                AssignDeadline(*best);
                ++reschedules_;
                // 이번 묶음에는 다시 고르지 않는다(다음 묶음이 새 기한으로 다시 본다).
                best->held = true;
                PushCommandEvent(events, *best, BeatCommandEventKind::Rescheduled, best->deadline,
                                 reason);
                continue;
            }
        }

        PushCommandEvent(events, *best, BeatCommandEventKind::AboutToStart, best->effectiveFrame);
        ApplyCommitted(*best, events);
    }
}

void BeatScheduler::DeliverStarted(Array<BeatEventRecord>& events) noexcept {
    for (Pending& pending : pending_) {
        if (pending.live && pending.committed && pending.effectiveFrame <= lastCompleted_) {
            PushCommandEvent(events, pending, BeatCommandEventKind::Started,
                             pending.effectiveFrame);
            pending = Pending{};
        }
    }
}

// --- 메트로놈 ---

void BeatScheduler::EmitMetronome(Array<BeatEventRecord>& events) noexcept {
    uint32 budget = MaxBeatEventsPerBatch;
    for (Subscription& subscription : subscriptions_) {
        if (!subscription.live || budget == 0) {
            continue;
        }

        const Clock& clock = clocks_[subscription.clock];
        if (!clock.live || clock.state != BeatClockRunState::Running) {
            continue;
        }

        const uint64 end = schedulingFrame_ + AnticipationFrames(clock, subscription.anticipation);
        const uint64 from = subscription.marker + 1;
        if (from > end) {
            continue;
        }

        // 길이마다 다음 후보를 두고 가장 이른 frame부터 꺼낸다(k-way 병합 — 상한에서 끊어도 어느
        // 길이의 경계도 건너뛰지 않는다). 같은 frame 묶음이 남은 칸에 다 들지 않으면 그 앞에서
        // 끊고 표지를 그 앞에 둔다.
        uint64 next[audio::BeatQuantizationCount] = {};
        bool active[audio::BeatQuantizationCount] = {};
        for (uint32 bit = 0; bit < audio::BeatQuantizationCount; ++bit) {
            if ((subscription.durationMask & (1u << bit)) == 0) {
                continue;
            }

            audio::BeatBoundary boundary;
            boundary.quantization = static_cast<audio::BeatQuantization>(bit);
            boundary.reference = audio::BeatReference::CurrentTimeRelative;
            active[bit] = NextBoundary(clock, boundary, from, next[bit]) && next[bit] <= end;
        }

        uint64 marker = end;
        for (;;) {
            uint64 frame = BeatNoFrame;
            uint32 group = 0;
            for (uint32 bit = 0; bit < audio::BeatQuantizationCount; ++bit) {
                if (!active[bit]) {
                    continue;
                }

                if (next[bit] < frame) {
                    frame = next[bit];
                    group = 1;
                } else if (next[bit] == frame) {
                    ++group;
                }
            }

            if (group == 0) {
                break;
            }

            if (group > budget) {
                marker = frame - 1;
                ++deferredEvents_;
                break;
            }

            const audio::BeatTransport transport = TransportAt(clock, frame);
            for (uint32 bit = 0; bit < audio::BeatQuantizationCount; ++bit) {
                if (!active[bit] || next[bit] != frame) {
                    continue;
                }

                BeatEventRecord record;
                record.metronome = true;
                record.tick.subscription = subscription.id;
                record.tick.clock = BeatClockId{subscription.clock, clock.generation};
                record.tick.duration = static_cast<audio::BeatQuantization>(bit);
                record.tick.transport = transport;
                record.tick.mixFrame = frame;
                record.tick.anticipated = frame > schedulingFrame_;
                Push(events, record);
                --budget;
                audio::BeatBoundary boundary;
                boundary.quantization = static_cast<audio::BeatQuantization>(bit);
                boundary.reference = audio::BeatReference::CurrentTimeRelative;
                active[bit] =
                    NextBoundary(clock, boundary, frame + 1, next[bit]) && next[bit] <= end;
            }
        }

        subscription.marker = marker;
    }
}

// --- 묶음 ---

void BeatScheduler::Prune(Clock& clock, uint64 frame) noexcept {
    while (clock.segmentCount >= 2 && clock.segments[1].startFrame <= frame) {
        for (uint32 index = 1; index < clock.segmentCount; ++index) {
            clock.segments[index - 1] = clock.segments[index];
        }

        --clock.segmentCount;
    }

    while (clock.sectionCount >= 2 && clock.sections[1].startFrame <= frame) {
        for (uint32 index = 1; index < clock.sectionCount; ++index) {
            clock.sections[index - 1] = clock.sections[index];
        }

        --clock.sectionCount;
    }
}

void BeatScheduler::WriteSnapshots(const BeatFrameContext& frames,
                                   BeatClockSnapshot (&snapshots)[MaxBeatClocks]) noexcept {
    for (uint32 slot = 0; slot < MaxBeatClocks; ++slot) {
        const Clock& clock = clocks_[slot];
        BeatClockSnapshot& snapshot = snapshots[slot];
        snapshot = BeatClockSnapshot{};
        if (!clock.live) {
            continue;
        }

        snapshot.live = true;
        snapshot.id = BeatClockId{slot, clock.generation};
        snapshot.controlNanoseconds = frames.controlNanoseconds;
        BeatClockInfo& info = snapshot.info;
        info.state = clock.state;
        info.framesPerTick = clock.segmentCount != 0
                                 ? FramesPerTickAt(clock, frames.completedMixFrame)
                                 : clock.restFramesPerTick;
        info.beatsPerMinute =
            info.framesPerTick > 0.0
                ? BeatBpmNumerator * static_cast<double>(sampleRate_) / info.framesPerTick
                : 0.0;
        if (clock.sectionCount != 0) {
            info.signature = SectionAt(clock, frames.completedMixFrame).signature;
        }

        info.renderMixFrame = frames.completedMixFrame;
        info.audibleMixFrame = frames.audibleMixFrame;
        info.renderTransport = TransportAt(clock, frames.completedMixFrame);
        info.audibleTransport = TransportAt(clock, frames.audibleMixFrame);
        if (clock.state != BeatClockRunState::Stopped && clock.sectionCount != 0) {
            info.audibleTicks = TicksAt(clock, frames.audibleMixFrame);
            info.anchorTicks = SectionAt(clock, frames.audibleMixFrame).info.anchorTicks;
        }

        const uint64 elapsed = clock.state == BeatClockRunState::Stopped
                                   ? 0
                                   : ElapsedAt(clock, frames.completedMixFrame);
        info.secondsSinceStart =
            sampleRate_ != 0 ? static_cast<double>(elapsed) / static_cast<double>(sampleRate_)
                             : 0.0;
    }
}

void BeatScheduler::Process(Span<const BeatControlCommand> commands, const BeatFrameContext& frames,
                            Array<BeatEventRecord>& events,
                            BeatClockSnapshot (&snapshots)[MaxBeatClocks]) noexcept {
    BeginBatch(commands, frames, BeatPlayHooks{}, events);
    CommitBatch(events);
    EndBatch(frames, events, snapshots);
}

void BeatScheduler::BeginBatch(Span<const BeatControlCommand> commands,
                               const BeatFrameContext& frames, const BeatPlayHooks& hooks,
                               Array<BeatEventRecord>& events) noexcept {
    hooks_ = hooks;
    for (Pending& pending : pending_) {
        pending.held = false;
    }
    // 일정 기준 여유: 콜백이 블록 여럿이면 AudioRT가 한 번에 그만큼 렌더한다. lateCommands가 늘면
    // 한 블록 올린다(3.52.2절).
    uint32 leadBlocks = MinBeatScheduleLeadBlocks;
    if (frames.blockFrames != 0) {
        const uint32 fromCallback =
            (frames.callbackFrames + frames.blockFrames - 1) / frames.blockFrames + 1;
        leadBlocks = fromCallback > leadBlocks ? fromCallback : leadBlocks;
    }

    if (frames.lateCommands > lastLateCommands_) {
        lastLateCommands_ = frames.lateCommands;
        if (leadBlocks + extraLeadBlocks_ < MaxBeatScheduleLeadBlocks) {
            ++extraLeadBlocks_;
            Log::Warning(LogAudioBeat,
                         "Beat clock commands reached the mixer late; scheduling lead is now "
                         "{Blocks} blocks",
                         leadBlocks + extraLeadBlocks_);
        }
    }

    leadBlocks += extraLeadBlocks_;
    leadBlocks = leadBlocks > MaxBeatScheduleLeadBlocks ? MaxBeatScheduleLeadBlocks : leadBlocks;
    schedulingFrame_ = frames.completedMixFrame + uint64{leadBlocks} * frames.blockFrames;

    // 확정 여유: 최근 묶음 간격의 최댓값(상한 100 ms)이다.
    if (haveLastCompleted_ && frames.completedMixFrame >= lastCompleted_) {
        intervals_[intervalCursor_] = frames.completedMixFrame - lastCompleted_;
        intervalCursor_ = (intervalCursor_ + 1) % BeatIntervalHistory;
    }

    lastCompleted_ = frames.completedMixFrame;
    haveLastCompleted_ = true;
    uint64 maxInterval = 0;
    for (const uint64 interval : intervals_) {
        maxInterval = interval > maxInterval ? interval : maxInterval;
    }

    const uint64 cap = uint64{MaxBeatCommitIntervalMs} * sampleRate_ / 1000;
    commitHorizon_ = schedulingFrame_ + (maxInterval < cap ? maxInterval : cap);

    UpdateScenePause(frames, events);
    for (const BeatControlCommand& command : commands) {
        ApplyCommand(command, events);
    }
}

bool BeatScheduler::QueuePlay(uint32 playSlot, BeatClockId clock, BeatCommandId command,
                              const audio::BeatBoundary& boundary,
                              Array<BeatEventRecord>& events) noexcept {
    BeatControlCommand queued;
    queued.type = BeatControlCommandType::Quantized;
    queued.clock = clock;
    queued.command = command;
    queued.quantized = BeatQuantizedKind::Play;
    queued.boundary = boundary;
    Clock* target = FindClock(clock);
    if (target == nullptr) {
        BeatEventRecord record;
        record.command.command = command;
        record.command.clock = clock;
        record.command.kind = BeatCommandEventKind::FailedToQueue;
        record.command.mixFrame = schedulingFrame_;
        Push(events, record);
        return false;
    }

    return ApplyQuantized(queued, *target, events, playSlot);
}

void BeatScheduler::CommitBatch(Array<BeatEventRecord>& events) noexcept {
    CommitDue(events);
}

void BeatScheduler::EndBatch(const BeatFrameContext& frames, Array<BeatEventRecord>& events,
                             BeatClockSnapshot (&snapshots)[MaxBeatClocks]) noexcept {
    DeliverStarted(events);
    EmitRevocations(events);
    EmitMetronome(events);
    // 들리는 frame(렌더보다 앞)까지 남긴다(그 frame의 스냅숏이 지난 구간을 잃지 않게).
    const uint64 keep = frames.audibleMixFrame < frames.completedMixFrame
                            ? frames.audibleMixFrame
                            : frames.completedMixFrame;
    for (Clock& clock : clocks_) {
        if (clock.live) {
            Prune(clock, keep);
        }
    }

    WriteSnapshots(frames, snapshots);
    hooks_ = BeatPlayHooks{};
}

void BeatScheduler::CancelPlay(uint32 playSlot, Array<BeatEventRecord>& events) noexcept {
    for (Pending& pending : pending_) {
        if (pending.live && pending.kind == BeatQuantizedKind::Play &&
            pending.playSlot == playSlot) {
            PushCommandEvent(events, pending, BeatCommandEventKind::Canceled, schedulingFrame_);
            pending = Pending{};
        }
    }
}

uint32 BeatScheduler::ClockCount() const noexcept {
    uint32 count = 0;
    for (const Clock& clock : clocks_) {
        count += clock.live ? 1u : 0u;
    }

    return count;
}

void BeatScheduler::RemoveScene(uint32 scene, uint32 epoch,
                                Array<BeatEventRecord>& events) noexcept {
    for (uint32 slot = 0; slot < MaxBeatClocks; ++slot) {
        if (clocks_[slot].live && clocks_[slot].scene == scene &&
            clocks_[slot].sceneEpoch == epoch) {
            DestroyClock(slot, events);
        }
    }
}

} // namespace rocks::engine_audio_detail
