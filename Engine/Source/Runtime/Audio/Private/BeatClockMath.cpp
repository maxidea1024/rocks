#include <Audio/BeatClockMath.h>

#include <Platform/PlatformMath.h>

namespace rocks::audio {

namespace {

using platform::PlatformMath;

// tick 비교 허용 오차다(셋잇단 4/3 등 double 격자 합의 오차보다 충분히 크다 — frame 반올림 오차는
// NextBoundaryFrame이 frame 영역에서 판정한다).
constexpr double BeatTickEpsilon = 1e-9;
// BPM → tick당 frame 배수다(60 s / 8 tick per beat = 7.5 — UE 식).
constexpr double BeatSecondsPerTickAtOneBpm = 7.5;
constexpr double BeatMillisecondsPerSecond = 1000.0;
// pulse 길이 안의 Beat·Bar다(UE GetFramesPerDuration — 4분음표·온음표).
constexpr double BeatPulseBeatTicks = 8.0;
constexpr double BeatPulseBarTicks = 32.0;
// frame 영역 경계 판정의 반 frame이다.
constexpr double BeatHalfFrame = 0.5;

double PulseValueTicks(const BeatSignatureInfo& info, BeatQuantization value) noexcept {
    if (value == BeatQuantization::Beat) {
        return BeatPulseBeatTicks;
    }

    if (value == BeatQuantization::Bar) {
        return BeatPulseBarTicks;
    }

    return BeatQuantizationTicks(info, value);
}

// 복합 박자 pulse 격자에서 bar 안 위치 inBar 뒤의 첫 pulse 경계 순번(bar 시작 0, pulseCount면 다음
// bar 시작)이다.
uint32 NextPulseIndex(const BeatSignatureInfo& info, double inBar) noexcept {
    double cumulative = 0.0;
    for (uint32 index = 0; index < info.pulseCount; ++index) {
        cumulative += info.pulseTicks[index];
        if (cumulative > inBar + BeatTickEpsilon) {
            return index + 1;
        }
    }

    return info.pulseCount;
}

double PulseStartTicks(const BeatSignatureInfo& info, uint32 index) noexcept {
    double cumulative = 0.0;
    for (uint32 pulse = 0; pulse < index && pulse < info.pulseCount; ++pulse) {
        cumulative += info.pulseTicks[pulse];
    }

    return cumulative;
}

double ClampMultiplier(float multiplier) noexcept {
    if (!(multiplier >= 1.0f)) {
        return 1.0;
    }

    return multiplier > MaxBeatMultiplier ? static_cast<double>(MaxBeatMultiplier)
                                          : static_cast<double>(multiplier);
}

} // namespace

double BeatNoteTicks(BeatNoteValue note) noexcept {
    switch (note) {
    case BeatNoteValue::Half:
        return 16.0;
    case BeatNoteValue::Quarter:
        return 8.0;
    case BeatNoteValue::Eighth:
        return 4.0;
    case BeatNoteValue::Sixteenth:
        return 2.0;
    case BeatNoteValue::ThirtySecond:
        return 1.0;
    }

    return 8.0;
}

double BeatQuantizationTicks(const BeatSignatureInfo& info,
                             BeatQuantization quantization) noexcept {
    switch (quantization) {
    case BeatQuantization::Bar:
        return info.barTicks;
    case BeatQuantization::Beat:
        return info.beatTicks;
    case BeatQuantization::ThirtySecondNote:
    case BeatQuantization::Tick:
        return 1.0;
    case BeatQuantization::SixteenthNote:
        return 2.0;
    case BeatQuantization::EighthNote:
        return 4.0;
    case BeatQuantization::QuarterNote:
        return 8.0;
    case BeatQuantization::HalfNote:
        return 16.0;
    case BeatQuantization::WholeNote:
        return 32.0;
    case BeatQuantization::DottedSixteenthNote:
        return 3.0;
    case BeatQuantization::DottedEighthNote:
        return 6.0;
    case BeatQuantization::DottedQuarterNote:
        return 12.0;
    case BeatQuantization::DottedHalfNote:
        return 24.0;
    case BeatQuantization::DottedWholeNote:
        return 48.0;
    case BeatQuantization::SixteenthNoteTriplet:
        return 4.0 / 3.0;
    case BeatQuantization::EighthNoteTriplet:
        return 8.0 / 3.0;
    case BeatQuantization::QuarterNoteTriplet:
        return 16.0 / 3.0;
    case BeatQuantization::HalfNoteTriplet:
        return 32.0 / 3.0;
    case BeatQuantization::None:
        return 0.0;
    }

    return 0.0;
}

Result<void> BuildBeatSignature(const BeatTimeSignature& signature,
                                BeatSignatureInfo& out) noexcept {
    if (signature.beats == 0 || signature.beats > MaxBeatsPerBar ||
        signature.pulseStepCount > MaxBeatPulseSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 step = 0; step < signature.pulseStepCount; ++step) {
        if (signature.pulseSteps[step].pulseValue == BeatQuantization::None) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    BeatSignatureInfo info;
    info.beatTicks = BeatNoteTicks(signature.beatType);
    info.barTicks = info.beatTicks * static_cast<double>(signature.beats);
    if (signature.pulseStepCount == 0) {
        out = info;
        return Result<void>::Success();
    }

    // pulse를 순서대로 bar에 채운다. bar를 넘는 pulse에서 자른다(UE는 Warning만 남기고 그대로 둔다
    // — 07장). 모자라면 마지막 길이로 채우고, 남은 자투리는 짧은 pulse 하나를 더해 bar를 정확히
    // 채운다(UE는 자투리를 남겨 beat 격자가 bar에서 어긋난다 — 07장).
    double length = 0.0;
    double last = 0.0;
    for (uint32 step = 0; step < signature.pulseStepCount && !info.pulseOverflow; ++step) {
        const BeatPulseStep& pulse = signature.pulseSteps[step];
        last = PulseValueTicks(info, pulse.pulseValue);
        for (uint32 count = 0; count < pulse.pulseCount; ++count) {
            if (length + last > info.barTicks + BeatTickEpsilon) {
                info.pulseOverflow = true;
                break;
            }

            if (info.pulseCount == MaxBeatPulsesPerBar) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            info.pulseTicks[info.pulseCount++] = last;
            length += last;
        }
    }

    while (!info.pulseOverflow && last > 0.0 && length + last <= info.barTicks + BeatTickEpsilon) {
        if (info.pulseCount == MaxBeatPulsesPerBar) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        info.pulseTicks[info.pulseCount++] = last;
        length += last;
    }

    if (length < info.barTicks - BeatTickEpsilon) {
        if (info.pulseCount == MaxBeatPulsesPerBar) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        info.pulseTicks[info.pulseCount++] = info.barTicks - length;
    }

    bool constant = info.pulseCount > 0;
    for (uint32 index = 1; index < info.pulseCount && constant; ++index) {
        constant =
            PlatformMath::Abs(info.pulseTicks[index] - info.pulseTicks[0]) <= BeatTickEpsilon;
    }

    if (constant) {
        info.beatTicks = info.pulseTicks[0];
        info.pulseCount = 0;
    }

    out = info;
    return Result<void>::Success();
}

double FramesPerTickOf(const BeatTempo& tempo, uint32 sampleRate) noexcept {
    const double value = tempo.value;
    if (sampleRate == 0 || !(value > 0.0) || !PlatformMath::IsFinite(value)) {
        return 0.0;
    }

    double frames = 0.0;
    switch (tempo.kind) {
    case BeatTempo::Kind::BeatsPerMinute:
        frames = BeatSecondsPerTickAtOneBpm * static_cast<double>(sampleRate) / value;
        break;
    case BeatTempo::Kind::MillisecondsPerTick:
        frames = value * static_cast<double>(sampleRate) / BeatMillisecondsPerSecond;
        break;
    case BeatTempo::Kind::FramesPerTick:
        frames = value;
        break;
    }

    if (!PlatformMath::IsFinite(frames)) {
        return 0.0;
    }

    return frames < MinBeatFramesPerTick ? MinBeatFramesPerTick : frames;
}

double NextBoundaryTicks(const BeatSignatureInfo& info, const BeatBoundary& boundary,
                         double transportTicks, bool transportZero) noexcept {
    const double t = transportTicks;
    if (boundary.quantization == BeatQuantization::None) {
        return t;
    }

    if (transportZero && boundary.fireOnClockStart) {
        return t;
    }

    const double multiplier = ClampMultiplier(boundary.multiplier);
    const uint64 whole = static_cast<uint64>(multiplier);
    const double fraction = multiplier - static_cast<double>(whole);
    const bool pulses = boundary.quantization == BeatQuantization::Beat && info.pulseCount > 0;
    const double length = BeatQuantizationTicks(info, boundary.quantization);
    const double bar = info.barTicks;
    // 격자는 박자표 기준점에서 센다. 기준점 앞이면 기준점을 첫 격자점으로 포함해 센다(기준점은 모든
    // 길이의 격자점 — 구간 시작 frame의 경계를 건너뛰지 않게, AU10a2 리뷰).
    const bool beforeAnchor = t < info.anchorTicks - BeatTickEpsilon;
    const double local = t > info.anchorTicks ? t - info.anchorTicks : 0.0;

    // 기준점 뒤 첫 격자점과 그 순번(transport 시작부터 — 기준 bar 순번 × bar당 칸 + 기준점 뒤
    // 순번)이다. 격자 위이면 그다음 점이다.
    double next = 0.0;
    uint64 index = 0;
    uint32 pulseIndex = 0;
    const uint64 barIndex = static_cast<uint64>(PlatformMath::Floor(local / bar + BeatTickEpsilon));
    if (beforeAnchor) {
        next = info.anchorTicks;
        index = pulses ? info.anchorBar * info.pulseCount
                       : static_cast<uint64>(static_cast<double>(info.anchorBar) * (bar / length) +
                                             BeatTickEpsilon);
    } else if (pulses) {
        const double inBar = local - static_cast<double>(barIndex) * bar;
        pulseIndex = NextPulseIndex(info, inBar);
        index = (info.anchorBar + barIndex) * info.pulseCount + pulseIndex;
        next = info.anchorTicks + static_cast<double>(barIndex) * bar +
               PulseStartTicks(info, pulseIndex);
        if (pulseIndex == info.pulseCount) {
            pulseIndex = 0;
        }
    } else {
        const uint64 localIndex =
            static_cast<uint64>(PlatformMath::Floor(local / length + BeatTickEpsilon)) + 1;
        next = info.anchorTicks + static_cast<double>(localIndex) * length;
        const double perBarCount = bar / length;
        index = static_cast<uint64>(static_cast<double>(info.anchorBar) * perBarCount +
                                    BeatTickEpsilon) +
                localIndex;
    }

    const bool simple =
        whole == 1 && fraction == 0.0 && boundary.reference != BeatReference::BarRelative;
    if (simple) {
        return next;
    }

    uint64 durationsLeft = whole - 1;
    if (boundary.reference == BeatReference::TransportRelative) {
        // 1부터 세어 multiplier번째마다다(UE CountNumSubdivisionsSinceStart — 셈 = 다음 점 순번,
        // Bar는 bar 시작을 세지 않아 하나 적다 — Metro 317–321).
        const uint64 count =
            boundary.quantization == BeatQuantization::Bar && index > 0 ? index - 1 : index;
        durationsLeft = (whole - 1 + whole - count % whole) % whole;
    } else if (boundary.reference == BeatReference::BarRelative) {
        const double perBar = pulses ? static_cast<double>(info.pulseCount) : bar / length;
        if (perBar >= 1.0 - BeatTickEpsilon) {
            // bar 안 multiplier번째(1부터)다. 지났으면 다음 bar의 같은 자리다(UE와 같다).
            const uint64 perBarWhole = static_cast<uint64>(perBar + BeatTickEpsilon);
            uint64 nextInBar = 0;
            if (boundary.quantization == BeatQuantization::Bar || beforeAnchor) {
                nextInBar = 0;
            } else if (pulses) {
                nextInBar = pulseIndex == 0 ? perBarWhole : pulseIndex;
            } else {
                const double inBar = local - static_cast<double>(barIndex) * bar;
                nextInBar =
                    static_cast<uint64>(PlatformMath::Floor(inBar / length + BeatTickEpsilon)) + 1;
            }

            const uint64 wanted = (whole - 1) % perBarWhole;
            const uint64 current = nextInBar % perBarWhole;
            durationsLeft = wanted >= current ? wanted - current : wanted + perBarWhole - current;
        }

        // bar보다 긴 길이는 지금부터 세기와 같다(UE는 bar 단위로 바꾸며 단위가 섞인 식을 쓴다 —
        // 07장).
    }

    if (pulses) {
        // 온전한 bar는 한 번에 건너뛰고 나머지 pulse만 돈다.
        double target = next + static_cast<double>(durationsLeft / info.pulseCount) * bar;
        uint32 pulse = pulseIndex;
        for (uint64 step = 0; step < durationsLeft % info.pulseCount; ++step) {
            target += info.pulseTicks[pulse];
            pulse = pulse + 1 == info.pulseCount ? 0 : pulse + 1;
        }

        return target + fraction * info.pulseTicks[pulse];
    }

    return next + (static_cast<double>(durationsLeft) + fraction) * length;
}

BeatTransport BeatTransportAt(const BeatSignatureInfo& info, double transportTicks) noexcept {
    BeatTransport transport;
    const double local =
        transportTicks > info.anchorTicks ? transportTicks - info.anchorTicks : 0.0;
    const double barIndex = PlatformMath::Floor(local / info.barTicks + BeatTickEpsilon);
    double inBar = local - barIndex * info.barTicks;
    inBar = inBar < 0.0 ? 0.0 : inBar;
    transport.bars = static_cast<uint32>(info.anchorBar + static_cast<uint64>(barIndex)) + 1;
    if (info.pulseCount > 0) {
        double start = 0.0;
        for (uint32 pulse = 0; pulse < info.pulseCount; ++pulse) {
            const double length = info.pulseTicks[pulse];
            if (inBar < start + length - BeatTickEpsilon || pulse + 1 == info.pulseCount) {
                transport.beat = pulse + 1;
                const double fraction = (inBar - start) / length;
                transport.beatFraction = static_cast<float>(fraction < 0.0 ? 0.0 : fraction);
                return transport;
            }

            start += length;
        }
    }

    const double beatIndex = PlatformMath::Floor(inBar / info.beatTicks + BeatTickEpsilon);
    transport.beat = static_cast<uint32>(beatIndex) + 1;
    const double fraction = (inBar - beatIndex * info.beatTicks) / info.beatTicks;
    transport.beatFraction = static_cast<float>(fraction < 0.0 ? 0.0 : fraction);
    return transport;
}

double BeatTicksAtFrame(const BeatTempoSegment& segment, uint64 frame) noexcept {
    if (frame <= segment.startFrame || !(segment.framesPerTick > 0.0)) {
        return segment.startTicks;
    }

    return segment.startTicks +
           static_cast<double>(frame - segment.startFrame) / segment.framesPerTick;
}

uint64 BeatFrameAtTicks(const BeatTempoSegment& segment, double ticks) noexcept {
    if (!(ticks > segment.startTicks)) {
        return segment.startFrame;
    }

    return segment.startFrame + static_cast<uint64>(PlatformMath::Round(
                                    (ticks - segment.startTicks) * segment.framesPerTick));
}

uint64 NextBoundaryFrame(const BeatTempoSegment& segment, const BeatSignatureInfo& info,
                         const BeatBoundary& boundary, uint64 fromFrame,
                         bool transportZero) noexcept {
    if (!(segment.framesPerTick > 0.0)) {
        return fromFrame;
    }

    // fromFrame으로 반올림되는 경계까지 포함하도록 반 frame 앞에서 찾는다.
    const double halfFrameTicks = BeatHalfFrame / segment.framesPerTick;
    double from = BeatTicksAtFrame(segment, fromFrame) - halfFrameTicks;
    if (transportZero) {
        from = BeatTicksAtFrame(segment, fromFrame);
    }

    double ticks = NextBoundaryTicks(info, boundary, from, transportZero);
    uint64 frame = BeatFrameAtTicks(segment, ticks);
    // 반올림이 fromFrame 앞이면(경계가 반 frame 앞) 그다음 경계다.
    if (frame < fromFrame && boundary.quantization != BeatQuantization::None) {
        ticks = NextBoundaryTicks(info, boundary, ticks, false);
        frame = BeatFrameAtTicks(segment, ticks);
    }

    return frame < fromFrame ? fromFrame : frame;
}

} // namespace rocks::audio
