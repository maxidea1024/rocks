#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Result.h>

// 박자 시계의 순수 계산이다(Docs/Design/AudioSystem 3.52절 AU10a — UE 5.8 Quartz 대응). 단위는
// tick(= 32분음표)이고 tempo는 tick당 frame(double)이다. transport 위치는 transport 시작부터의 tick
// 수(double)이며, 경계는 그 위의 격자다. 누적 빼기가 아니라 구간 시작 + tick 수 × FramesPerTick으로
// 바로 구하므로 오차가 쌓이지 않는다. Object·스레드와 무관하다(제어 쪽·오프라인 재현·시험).
//
// 사용 예:
//   BeatSignatureInfo info;
//   (void)BuildBeatSignature(BeatTimeSignature{}, info);         // 4/4
//   const double framesPerTick = FramesPerTickOf(BeatTempo::Bpm(120.0), 48000);
//   BeatBoundary boundary;
//   boundary.quantization = BeatQuantization::Bar;
//   const double target = NextBoundaryTicks(info, boundary, transportTicks, false);
namespace rocks::audio {

// 경계 단위다(UE EQuartzCommandQuantization과 같은 순서 — None은 즉시).
enum class BeatQuantization : uint8 {
    Bar,
    Beat,
    ThirtySecondNote,
    SixteenthNote,
    EighthNote,
    QuarterNote,
    HalfNote,
    WholeNote,
    DottedSixteenthNote,
    DottedEighthNote,
    DottedQuarterNote,
    DottedHalfNote,
    DottedWholeNote,
    SixteenthNoteTriplet,
    EighthNoteTriplet,
    QuarterNoteTriplet,
    HalfNoteTriplet,
    Tick,
    None
};

// None을 뺀 경계 단위 수다(메트로놈 구독 비트 수).
inline constexpr uint32 BeatQuantizationCount = static_cast<uint32>(BeatQuantization::None);

// 박자표 분모다(UE EQuartzTimeSignatureQuantization — 1/2–1/32).
enum class BeatNoteValue : uint8 {
    Half,
    Quarter,
    Eighth,
    Sixteenth,
    ThirtySecond
};

// 경계를 세는 기준점이다(UE EQuarztQuantizationReference).
enum class BeatReference : uint8 {
    // 이번 bar 안에서 multiplier번째(1부터).
    BarRelative,
    // transport 시작부터 multiplier번째마다.
    TransportRelative,
    // 지금부터 multiplier개 뒤.
    CurrentTimeRelative
};

// 복합 박자 pulse 한 칸이다(UE FQuartzPulseOverrideStep — 길이 pulseValue를 pulseCount번).
struct BeatPulseStep {
    uint32 pulseCount = 1;
    BeatQuantization pulseValue = BeatQuantization::Beat;
};

inline constexpr uint32 MaxBeatPulseSteps = 16;
// bar 하나의 pulse 칸 상한이다(1/32 tick 단위 bar의 최대 칸 — 32/2 × 최대 beats는 넘지 않게
// 자른다).
inline constexpr uint32 MaxBeatPulsesPerBar = 64;
// 박자표 beats 상한이다(bar 길이 tick이 double로 정확하게).
inline constexpr uint32 MaxBeatsPerBar = 64;

// 박자표다(UE FQuartzTimeSignature — 기본 4/4, pulse override 없음).
struct BeatTimeSignature {
    uint32 beats = 4;
    BeatNoteValue beatType = BeatNoteValue::Quarter;
    BeatPulseStep pulseSteps[MaxBeatPulseSteps] = {};
    uint32 pulseStepCount = 0;
};

// 박자표에서 계산한 bar·beat 길이(tick)와 복합 박자 pulse 길이다. 격자는 기준점(anchorTicks — 이
// 박자표가 적용된 bar의 시작 tick, anchorBar — 그 bar의 0부터 순번)에서 센다. 박자표를 바꾸면 지금
// bar는 옛 길이로 끝나고 다음 bar부터 새 박자표다(UE는 bar의 남은 frame을 이어 감 — 3.52.2절).
struct BeatSignatureInfo {
    double anchorTicks = 0.0;
    uint64 anchorBar = 0;
    double barTicks = 32.0;
    double beatTicks = 8.0;
    // 길이가 서로 다른 pulse가 있을 때만(UE PulseDurations — 모두 같으면 비운다) bar 안 순서다.
    double pulseTicks[MaxBeatPulsesPerBar] = {};
    uint32 pulseCount = 0;
    // pulse가 bar를 넘쳐 잘랐는지다(UE Warning).
    bool pulseOverflow = false;
};

// tempo 지정이다(UE SetBeatsPerMinute·SetMillisecondsPerTick·SetFramesPerTick).
struct BeatTempo {
    enum class Kind : uint8 {
        BeatsPerMinute,
        MillisecondsPerTick,
        FramesPerTick
    };

    Kind kind = Kind::BeatsPerMinute;
    double value = 60.0;

    static constexpr BeatTempo Bpm(double bpm) noexcept {
        return BeatTempo{Kind::BeatsPerMinute, bpm};
    }

    static constexpr BeatTempo Milliseconds(double millisecondsPerTick) noexcept {
        return BeatTempo{Kind::MillisecondsPerTick, millisecondsPerTick};
    }

    static constexpr BeatTempo Frames(double framesPerTick) noexcept {
        return BeatTempo{Kind::FramesPerTick, framesPerTick};
    }
};

// multiplier 상한이다(무한대·아주 큰 값의 정수 변환·pulse 반복을 막는다 — 엔진 API는 넘으면
// InvalidArgument).
inline constexpr float MaxBeatMultiplier = 1024.0f;

// 박자 경계다(UE FQuartzQuantizationBoundary 필드·기본값). 기본 기준점이 BarRelative이므로
// quantization Bar는 multiplier와 무관하게 늘 다음 bar다(UE와 같다 — "bar 4개 뒤"는
// TransportRelative·CurrentTimeRelative).
struct BeatBoundary {
    BeatQuantization quantization = BeatQuantization::None;
    // 1 이상(소수 허용 — 1 미만·비유한은 1, MaxBeatMultiplier 초과는 그 값으로 자른다).
    float multiplier = 1.0f;
    BeatReference reference = BeatReference::BarRelative;
    // transport 0(시작 직후)이면 첫 frame에 실행한다. 거짓이면 그 길이 하나를 더 기다린다.
    bool fireOnClockStart = true;
    bool cancelIfClockNotRunning = false;
    bool resetClockOnQueued = false;
    bool resumeClockOnQueued = false;
};

// tick 하나의 최소 frame이다(UE IsValid — FramesPerTick ≥ 1).
inline constexpr double MinBeatFramesPerTick = 1.0;

// q의 길이(tick)다. Bar·Beat는 박자표를, 나머지는 고정 배수를 쓴다(Beat의 복합 pulse는
// BeatPulseTicksAt). None은 0이다.
ROCKS_AUDIO_API double BeatQuantizationTicks(const BeatSignatureInfo& info,
                                             BeatQuantization quantization) noexcept;

// 박자표 분모 하나의 tick이다(1/2 = 16 … 1/32 = 1).
ROCKS_AUDIO_API double BeatNoteTicks(BeatNoteValue note) noexcept;

// 박자표에서 길이를 계산한다(UE FQuartzMetronome::RecalculateDurations). pulse 길이의 Beat는
// 4분음표 (8 tick), Bar는 온음표(32 tick)다(UE GetFramesPerDuration — 박자표와 무관). pulse는
// 순서대로 bar를 채우고, 모자라면 마지막 길이로 채우며, 넘치면 거기서 자르고(pulseOverflow), 남은
// 자투리는 짧은 pulse 하나를 더해 bar를 정확히 채운다(07장). 모든 pulse 길이가 같으면 pulse 표를
// 비운다. 기준점은 0이다(엔진이 박자표 구간마다 채운다). 오류: beats가 0이거나 MaxBeatsPerBar 초과,
// pulseStepCount 초과, pulseValue가 None이면 InvalidArgument, pulse 칸이 MaxBeatPulsesPerBar를
// 넘으면 CapacityExceeded.
ROCKS_AUDIO_API Result<void> BuildBeatSignature(const BeatTimeSignature& signature,
                                                BeatSignatureInfo& out) noexcept;

// tempo를 tick당 frame으로 바꾼다(UE 식 — BPM: 7.5 × rate / BPM, ms: ms × rate / 1000). 1 frame
// 미만은 MinBeatFramesPerTick이다. 비유한·0 이하 값과 rate 0은 0(무효 — 부르는 쪽이 오류로 다룬다).
ROCKS_AUDIO_API double FramesPerTickOf(const BeatTempo& tempo, uint32 sampleRate) noexcept;

// transport tick t 뒤의 다음 경계 tick이다(UE FQuartzMetronome::GetFramesUntilBoundary를 tick
// 영역으로). transportZero(시작 뒤 아직 진행 없음)이고 fireOnClockStart면 t 그대로다. 격자는
// transport 시작에 맞춘 q 길이의 배수(Beat의 복합 pulse는 bar마다 pulse 순서)이고, t가 격자
// 위이면 그다음 점이다. multiplier·기준점은 BeatBoundary 주석과 같다. None은 t다. t가 박자표
// 기준점(anchorTicks) 앞이면 기준점을 첫 격자점으로 포함해 센다(기준점은 bar 시작).
ROCKS_AUDIO_API double NextBoundaryTicks(const BeatSignatureInfo& info,
                                         const BeatBoundary& boundary, double transportTicks,
                                         bool transportZero) noexcept;

// transport tick의 위치다(UE FQuartzTransportTimeStamp — bars·beat는 1부터). 시작 전에도 1·1이다(UE
// timestamp는 첫 tick 전 0·0 — 엔진 조회는 실행 상태를 따로 싣는다).
struct BeatTransport {
    uint32 bars = 1;
    uint32 beat = 1;
    float beatFraction = 0.0f;
};

ROCKS_AUDIO_API BeatTransport BeatTransportAt(const BeatSignatureInfo& info,
                                              double transportTicks) noexcept;

// tempo 구간이다: startFrame(mix frame)부터 startTicks(transport tick)에서 framesPerTick으로 간다.
struct BeatTempoSegment {
    uint64 startFrame = 0;
    double startTicks = 0.0;
    double framesPerTick = 0.0;
};

// 구간 위 mix frame의 transport tick이다(frame < startFrame이면 startTicks).
ROCKS_AUDIO_API double BeatTicksAtFrame(const BeatTempoSegment& segment, uint64 frame) noexcept;

// 구간 위 transport tick의 mix frame이다(UE처럼 반올림 — ticks < startTicks면 startFrame).
ROCKS_AUDIO_API uint64 BeatFrameAtTicks(const BeatTempoSegment& segment, double ticks) noexcept;

// fromFrame 이상의 첫 경계 frame이다(frame 영역 판정 — 경계 tick을 반올림한 frame이 fromFrame과
// 같으면 그 경계다). 메트로놈 구간 (표지, 끝]은 fromFrame = 표지 + 1로 부른다. transportZero는
// NextBoundaryTicks와 같다.
ROCKS_AUDIO_API uint64 NextBoundaryFrame(const BeatTempoSegment& segment,
                                         const BeatSignatureInfo& info,
                                         const BeatBoundary& boundary, uint64 fromFrame,
                                         bool transportZero) noexcept;

} // namespace rocks::audio
