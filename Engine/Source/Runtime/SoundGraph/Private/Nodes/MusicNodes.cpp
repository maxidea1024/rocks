#include "SoundNodeList.h"

#include <Platform/PlatformMath.h>

// 주파수·음계 노드다(Docs/Design/AudioSystem 3.57.43절 f6f — UE
// MetasoundLinearToLogFrequencyNode·MetasoundMidiNoteQuantizerNode· MetasoundMidiScaleToArrayNode,
// SignalProcessing Dsp·MidiNoteQuantizer).
namespace rocks::soundgraph::nodes {

namespace {

usize MusicNoState(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void MusicNoInit(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

// Note Quantizer 기본 노트(UE)다.
constexpr float DefaultQuantizerNote = 60.0f;

// --- Linear To Log Frequency ---

constexpr float DefaultLogRangeMin = 20.0f;
constexpr float DefaultLogRangeMax = 20000.0f;
// UE SMALL_NUMBER·BIG_NUMBER다.
constexpr float LogFrequencySmall = 1.0e-8f;
constexpr float LogFrequencyBig = 3.4e38f;

Result<void> DescribeLinearToLogFrequency(const SoundNodeSettings&,
                                          SoundNodeLayout& layout) noexcept {
    layout.AddInput("Value", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Min Domain", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Max Domain", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Min Range", SoundPinType::Float, SoundValue::Float(DefaultLogRangeMin));
    layout.AddInput("Max Range", SoundPinType::Float, SoundValue::Float(DefaultLogRangeMax));
    layout.AddOutput("Frequency", SoundPinType::Float);
    return Result<void>::Success();
}

// UE GetLogFrequencyClamped다. 블록마다 다시 계산한다(UE는 Value가 바뀐 때만 — 범위 핀 변경을
// 놓친다: 고침).
void ExecuteLinearToLogFrequency(void*, const SoundNodeContext& context) noexcept {
    const float value = context.FloatIn(0);
    const float domainMin = context.FloatIn(1);
    const float domainMax = context.FloatIn(2);
    const float rangeMin =
        context.FloatIn(3) > LogFrequencySmall ? context.FloatIn(3) : LogFrequencySmall;
    const float rangeMax =
        context.FloatIn(4) > LogFrequencySmall ? context.FloatIn(4) : LogFrequencySmall;
    float& out = context.FloatOut(0);
    if (value <= domainMin) {
        out = rangeMin;
        return;
    }

    if (value >= domainMax) {
        out = rangeMax;
        return;
    }

    if (value != value) {
        out = rangeMin;
        return;
    }

    const float logMinRaw = platform::PlatformMath::Log(rangeMin);
    const float logMaxRaw = platform::PlatformMath::Log(rangeMax);
    const float logMin = logMinRaw > LogFrequencySmall ? logMinRaw : LogFrequencySmall;
    const float logMax = logMaxRaw < LogFrequencyBig ? logMaxRaw : LogFrequencyBig;
    const float alpha = (value - domainMin) / (domainMax - domainMin);
    out = platform::PlatformMath::Exp(logMin + alpha * (logMax - logMin));
}

// --- MIDI Note Quantizer ---

constexpr float MaxQuantizerNote = 1.0e12f;
constexpr float DefaultScaleRange = 12.0f;

Result<void> DescribeMidiNoteQuantizer(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Note In", SoundPinType::Float, SoundValue::Float(DefaultQuantizerNote));
    layout.AddInput("Root Note", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Scale Range In", SoundPinType::Float, SoundValue::Float(DefaultScaleRange));
    layout.AddInput("Scale Degrees", SoundPinType::FloatArray);
    layout.AddOutput("Note Out", SoundPinType::Float);
    return Result<void>::Success();
}

// 범위 안 값 v를 가장 가까운 degree 또는 범위(다음 뿌리)로 맞춘다(UE QuantizeValueToScaleDegree —
// 정렬 뒤 엄격 <: 같으면 범위가 이기고 degree끼리는 작은 쪽. Rocks는 정렬 없이 같은 규칙). UE는
// 꼭대기 후보를 늘 12로 둔다 — 범위(고침).
float QuantizeToDegree(float value, const float* degrees, uint32 count, float range) noexcept {
    float best = range;
    float bestDelta = value - range < 0.0f ? range - value : value - range;
    bool bestIsTop = true;
    for (uint32 index = 0; index < count; ++index) {
        const float degree = degrees[index];
        const float delta = value - degree < 0.0f ? degree - value : value - degree;
        if (delta < bestDelta || (delta == bestDelta && !bestIsTop && degree < best)) {
            best = degree;
            bestDelta = delta;
            bestIsTop = false;
        }
    }

    return best;
}

void ExecuteMidiNoteQuantizer(void*, const SoundNodeContext& context) noexcept {
    const SoundArrayView& degrees = context.ArrayIn(3);
    float note = context.FloatIn(0);
    // 배열이 비면 그대로(UE — 자르지 않음).
    if (degrees.count == 0) {
        context.FloatOut(0) = note;
        return;
    }

    note = note < -MaxQuantizerNote ? -MaxQuantizerNote
                                    : (note > MaxQuantizerNote ? MaxQuantizerNote : note);
    float root = context.FloatIn(1);
    root = root < 0.0f ? 0.0f : (root > MaxQuantizerNote ? MaxQuantizerNote : root);
    const float range = context.FloatIn(2) > 1.0f ? context.FloatIn(2) : 1.0f;
    const float delta = note - root;
    const float octave = platform::PlatformMath::Floor(delta / range);
    const float within = delta - range * octave;
    context.FloatOut(0) =
        range * octave + QuantizeToDegree(within, degrees.Elements<float>(), degrees.count, range) +
        root;
}

// --- Scale to Note Array ---

// UE EMusicalScale 표(MidiNoteQuantizer.cpp — 순서·값 그대로, 뿌리 위 반음, 12 제외)다.
struct MusicalScale {
    const float* degrees;
    uint32 degreeCount;
    const float* chord;
    uint32 chordCount;
};

constexpr float ScaleMajor[] = {0, 2, 4, 5, 7, 9, 11};
constexpr float ChordMajor[] = {0, 4, 7, 11};
constexpr float ScaleDorian[] = {0, 2, 3, 5, 7, 9, 10};
constexpr float ChordMinorSeventh[] = {0, 3, 7, 10};
constexpr float ScalePhrygian[] = {0, 1, 3, 5, 7, 8, 10};
constexpr float ScaleLydian[] = {0, 2, 4, 6, 7, 9, 11};
constexpr float ScaleMixolydian[] = {0, 2, 4, 5, 7, 9, 10};
constexpr float ChordDominantSeventh[] = {0, 4, 7, 10};
constexpr float ScaleAeolian[] = {0, 2, 3, 5, 7, 8, 10};
constexpr float ScaleLocrian[] = {0, 1, 3, 5, 6, 8, 10};
constexpr float ChordHalfDiminished[] = {0, 3, 6, 10};
constexpr float ScaleChromatic[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
constexpr float ChordChromatic[] = {0, 2, 4, 6, 8, 10};
constexpr float ScaleWholeTone[] = {0, 2, 4, 6, 8, 10};
constexpr float ChordWholeTone[] = {0, 4, 6, 10};
constexpr float ScaleDiminishedWholeTone[] = {0, 1, 3, 4, 6, 8, 10};
constexpr float ScaleMajorPentatonic[] = {0, 2, 4, 7, 9};
constexpr float ChordMajorTriad[] = {0, 4, 7};
constexpr float ScaleMinorPentatonic[] = {0, 3, 5, 7, 10};
constexpr float ScaleBlues[] = {0, 3, 5, 6, 7, 10};
constexpr float ScaleBebopMajor[] = {0, 2, 4, 6, 7, 8, 9, 11};
constexpr float ScaleBebopMinor[] = {0, 2, 3, 5, 7, 8, 9, 11};
constexpr float ChordMinorMajorSeventh[] = {0, 3, 7, 11};
constexpr float ScaleBebopDominant[] = {0, 2, 4, 5, 7, 9, 10, 11};
constexpr float ScaleHarmonicMajor[] = {0, 2, 4, 5, 7, 8, 11};
constexpr float ScaleHarmonicMinor[] = {0, 2, 3, 5, 7, 8, 11};
constexpr float ScaleMelodicMinor[] = {0, 2, 3, 5, 7, 9, 11};
constexpr float ScaleSixthModeHarmonicMinor[] = {0, 3, 4, 6, 7, 9, 11};
constexpr float ScaleLydianAugmented[] = {0, 2, 4, 6, 8, 9, 11};
constexpr float ChordAugmentedMajorSeventh[] = {0, 4, 8, 11};
constexpr float ScaleLydianDominant[] = {0, 2, 4, 6, 7, 9, 10};
constexpr float ScaleAugmented[] = {0, 3, 4, 7, 8, 11};
constexpr float ScaleDiminished[] = {0, 2, 3, 5, 6, 8, 9, 11};
constexpr float ChordDiminishedSeventh[] = {0, 3, 6, 9};
constexpr float ScaleDiminishedHalfStep[] = {0, 1, 3, 4, 6, 7, 9, 10};
constexpr float ChordDiminishedWholeStep[] = {0, 3, 6, 11};
constexpr float ScaleLocrianSharpTwo[] = {0, 2, 3, 5, 6, 8, 10};
constexpr float ScaleSpanish[] = {0, 1, 4, 5, 7, 8, 10};
constexpr float ScaleHindu[] = {0, 2, 4, 5, 7, 8, 10};

template <uint32 Degrees, uint32 Chord>
constexpr MusicalScale MakeScale(const float (&degrees)[Degrees],
                                 const float (&chord)[Chord]) noexcept {
    return MusicalScale{degrees, Degrees, chord, Chord};
}

// 0 Major … 29 Hindu(UE EMusicalScale 순서)다.
constexpr MusicalScale MusicalScales[] = {
    MakeScale(ScaleMajor, ChordMajor), MakeScale(ScaleDorian, ChordMinorSeventh),
    MakeScale(ScalePhrygian, ChordMinorSeventh), MakeScale(ScaleLydian, ChordMajor),
    MakeScale(ScaleMixolydian, ChordDominantSeventh), MakeScale(ScaleAeolian, ChordMinorSeventh),
    MakeScale(ScaleLocrian, ChordHalfDiminished), MakeScale(ScaleChromatic, ChordChromatic),
    MakeScale(ScaleWholeTone, ChordWholeTone),
    MakeScale(ScaleDiminishedWholeTone, ChordHalfDiminished),
    MakeScale(ScaleMajorPentatonic, ChordMajorTriad),
    MakeScale(ScaleMinorPentatonic, ChordMinorSeventh), MakeScale(ScaleBlues, ChordMinorSeventh),
    MakeScale(ScaleBebopMajor, ChordMajor),
    // UE: Bebop Minor 화음음 10은 음계 밖이다(그대로).
    MakeScale(ScaleBebopMinor, ChordMinorSeventh),
    MakeScale(ScaleBebopMinor, ChordMinorMajorSeventh), MakeScale(ScaleBebopDominant, ChordMajor),
    MakeScale(ScaleHarmonicMajor, ChordMajor),
    MakeScale(ScaleHarmonicMinor, ChordMinorMajorSeventh),
    MakeScale(ScaleMelodicMinor, ChordMinorMajorSeventh),
    MakeScale(ScaleSixthModeHarmonicMinor, ChordMajor),
    MakeScale(ScaleLydianAugmented, ChordAugmentedMajorSeventh),
    MakeScale(ScaleLydianDominant, ChordDominantSeventh),
    MakeScale(ScaleAugmented, ChordAugmentedMajorSeventh),
    MakeScale(ScaleDiminished, ChordDiminishedSeventh),
    MakeScale(ScaleDiminishedHalfStep, ChordDominantSeventh),
    MakeScale(ScaleDiminished, ChordDiminishedWholeStep),
    MakeScale(ScaleLocrianSharpTwo, ChordHalfDiminished),
    MakeScale(ScaleSpanish, ChordDominantSeventh), MakeScale(ScaleHindu, ChordDominantSeventh)};

constexpr int32 MusicalScaleCount =
    static_cast<int32>(sizeof(MusicalScales) / sizeof(MusicalScales[0]));
static_assert(MusicalScaleCount == 30, "UE EMusicalScale has 30 scales");

Result<void> DescribeScaleToNoteArray(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Scale Degrees", SoundPinType::Int, SoundValue::Int(0));
    layout.AddInput("Chord Tones Only", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddOutput("Scale Array Out", SoundPinType::FloatArray);
    return Result<void>::Success();
}

void ExecuteScaleToNoteArray(void*, const SoundNodeContext& context) noexcept {
    int32 index = context.IntIn(0);
    index = index < 0 ? 0 : (index >= MusicalScaleCount ? MusicalScaleCount - 1 : index);
    const MusicalScale& scale = MusicalScales[index];
    // 출력은 정적 표를 가리킨다(무할당).
    SoundArrayView& out = context.ArrayOut(0);
    if (context.BoolIn(1)) {
        out.data = scale.chord;
        out.count = scale.chordCount;
    } else {
        out.data = scale.degrees;
        out.count = scale.degreeCount;
    }
}

} // namespace

const SoundNodeType LinearToLogFrequencyNode{"Sound.LinearToLogFrequency",
                                             1,
                                             &DescribeLinearToLogFrequency,
                                             &MusicNoState,
                                             &MusicNoInit,
                                             &ExecuteLinearToLogFrequency,
                                             &CopySoundNodeState};

const SoundNodeType MidiNoteQuantizerNode{"Sound.MidiNoteQuantizer",
                                          1,
                                          &DescribeMidiNoteQuantizer,
                                          &MusicNoState,
                                          &MusicNoInit,
                                          &ExecuteMidiNoteQuantizer,
                                          &CopySoundNodeState};

const SoundNodeType ScaleToNoteArrayNode{"Sound.ScaleToNoteArray",
                                         1,
                                         &DescribeScaleToNoteArray,
                                         &MusicNoState,
                                         &MusicNoInit,
                                         &ExecuteScaleToNoteArray,
                                         &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
