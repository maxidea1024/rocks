#include <Audio/BeatClockMath.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AU10a1 박자 시계 순수 계산 시험이다(Docs/Design/AudioSystem 3.52절): UE 식 tempo 환산·최소 1
// frame, 길이 표, 박자표와 복합 박자 pulse(pulse 안 Beat·Bar 길이, 넘침 자르기, 자투리 pulse, 같은
// 길이면 버림, 칸 상한), 세 기준점(TransportRelative Bar는 하나 적게 셈)과
// fireOnClockStart·소수·상한 multiplier, 정수가 아닌 bar당 칸, 박자표 기준점, transport 위치, tempo
// 구간과 frame 영역 경계. 기대값은 손으로 계산했다.
using namespace rocks;
namespace beat_clock_math_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Rate = 48000;

bool Near(double left, double right) noexcept {
    return platform::PlatformMath::Abs(left - right) < 1e-6;
}

BeatSignatureInfo Signature(const BeatTimeSignature& signature) noexcept {
    BeatSignatureInfo info;
    if (!BuildBeatSignature(signature, info)) {
        platform::Fatal("BeatClockMathTests: signature failed");
    }

    return info;
}

BeatSignatureInfo FourFour() noexcept {
    return Signature(BeatTimeSignature{});
}

// 7/8 = 1/4 + 1/4 + 점 1/4 (8 + 8 + 12 tick).
BeatSignatureInfo SevenEight() noexcept {
    BeatTimeSignature signature;
    signature.beats = 7;
    signature.beatType = BeatNoteValue::Eighth;
    signature.pulseSteps[0] = BeatPulseStep{2, BeatQuantization::QuarterNote};
    signature.pulseSteps[1] = BeatPulseStep{1, BeatQuantization::DottedQuarterNote};
    signature.pulseStepCount = 2;
    return Signature(signature);
}

BeatBoundary Boundary(BeatQuantization quantization, float multiplier,
                      BeatReference reference) noexcept {
    BeatBoundary boundary;
    boundary.quantization = quantization;
    boundary.multiplier = multiplier;
    boundary.reference = reference;
    return boundary;
}

double Next(const BeatSignatureInfo& info, BeatQuantization quantization, float multiplier,
            BeatReference reference, double t) noexcept {
    return NextBoundaryTicks(info, Boundary(quantization, multiplier, reference), t, false);
}

} // namespace

TEST(Audio_BeatClock_TempoConversion) {
    CHECK(Near(FramesPerTickOf(BeatTempo::Bpm(120.0), Rate), 3000.0));
    CHECK(Near(FramesPerTickOf(BeatTempo::Bpm(60.0), Rate), 6000.0));
    CHECK(Near(FramesPerTickOf(BeatTempo::Milliseconds(10.0), Rate), 480.0));
    CHECK(Near(FramesPerTickOf(BeatTempo::Frames(0.5), Rate), MinBeatFramesPerTick));
    CHECK(Near(FramesPerTickOf(BeatTempo::Bpm(1e9), Rate), MinBeatFramesPerTick));
    CHECK(FramesPerTickOf(BeatTempo::Bpm(0.0), Rate) == 0.0);
    CHECK(FramesPerTickOf(BeatTempo::Bpm(120.0), 0) == 0.0);
    volatile double zero = 0.0;
    CHECK(FramesPerTickOf(BeatTempo::Bpm(zero / zero), Rate) == 0.0);
    CHECK(FramesPerTickOf(BeatTempo::Milliseconds(zero / zero), Rate) == 0.0);
    CHECK(FramesPerTickOf(BeatTempo::Frames(1.0 / zero), Rate) == 0.0);
    const BeatSignatureInfo info = FourFour();
    CHECK(Near(BeatQuantizationTicks(info, BeatQuantization::DottedQuarterNote), 12.0));
    CHECK(Near(BeatQuantizationTicks(info, BeatQuantization::QuarterNoteTriplet), 16.0 / 3.0));
    CHECK(Near(BeatQuantizationTicks(info, BeatQuantization::Bar), 32.0));
    CHECK(BeatQuantizationTicks(info, BeatQuantization::None) == 0.0);
}

TEST(Audio_BeatClock_Signatures) {
    BeatSignatureInfo info = SevenEight();
    CHECK(Near(info.barTicks, 28.0) && info.pulseCount == 3 && !info.pulseOverflow);
    CHECK(Near(info.pulseTicks[0], 8.0) && Near(info.pulseTicks[2], 12.0));

    // 기본 pulse step(Beat — pulse 안에서는 4분음표 8 tick)은 받는다. 4/4를 채워 같은 길이라 표를
    // 버린다.
    BeatTimeSignature defaults;
    defaults.pulseStepCount = 1;
    REQUIRE(BuildBeatSignature(defaults, info));
    CHECK(info.pulseCount == 0 && Near(info.beatTicks, 8.0));

    // 넘침은 bar에서 자른다(4/4에 1/4 다섯 — 넷만, 모두 같아 표를 버린다).
    BeatTimeSignature overflow;
    overflow.pulseSteps[0] = BeatPulseStep{5, BeatQuantization::QuarterNote};
    overflow.pulseStepCount = 1;
    REQUIRE(BuildBeatSignature(overflow, info));
    CHECK(info.pulseOverflow && info.pulseCount == 0 && Near(info.beatTicks, 8.0));

    // 자투리는 짧은 pulse 하나로 채운다: 5/8(20 tick)에 1/4 → 8, 8, 4.
    BeatTimeSignature remainder;
    remainder.beats = 5;
    remainder.beatType = BeatNoteValue::Eighth;
    remainder.pulseSteps[0] = BeatPulseStep{1, BeatQuantization::QuarterNote};
    remainder.pulseStepCount = 1;
    REQUIRE(BuildBeatSignature(remainder, info));
    CHECK(info.pulseCount == 3 && Near(info.pulseTicks[2], 4.0));

    BeatTimeSignature eighths;
    eighths.pulseSteps[0] = BeatPulseStep{2, BeatQuantization::EighthNote};
    eighths.pulseStepCount = 1;
    REQUIRE(BuildBeatSignature(eighths, info));
    CHECK(info.pulseCount == 0 && Near(info.beatTicks, 4.0));

    // pulse 칸 상한: 64/2 박자(1024 tick)를 1/32·1/16으로 채우면 칸이 넘친다.
    BeatTimeSignature crowded;
    crowded.beats = MaxBeatsPerBar;
    crowded.beatType = BeatNoteValue::Half;
    crowded.pulseSteps[0] = BeatPulseStep{1, BeatQuantization::ThirtySecondNote};
    crowded.pulseSteps[1] = BeatPulseStep{1, BeatQuantization::SixteenthNote};
    crowded.pulseStepCount = 2;
    CHECK(BuildBeatSignature(crowded, info).Error() == ErrorCode::CapacityExceeded);

    BeatTimeSignature bad;
    bad.beats = 0;
    CHECK(BuildBeatSignature(bad, info).Error() == ErrorCode::InvalidArgument);
    bad.beats = 4;
    bad.pulseSteps[0] = BeatPulseStep{1, BeatQuantization::None};
    bad.pulseStepCount = 1;
    CHECK(BuildBeatSignature(bad, info).Error() == ErrorCode::InvalidArgument);
}

TEST(Audio_BeatClock_Boundaries) {
    const BeatSignatureInfo info = FourFour();
    BeatBoundary beat = Boundary(BeatQuantization::Beat, 1.0f, BeatReference::CurrentTimeRelative);
    // transport 0: fireOnClockStart면 지금, 아니면 하나 뒤.
    CHECK(NextBoundaryTicks(info, beat, 0.0, true) == 0.0);
    beat.fireOnClockStart = false;
    CHECK(Near(NextBoundaryTicks(info, beat, 0.0, true), 8.0));
    using enum BeatQuantization;
    using enum BeatReference;
    CHECK(Near(Next(info, Beat, 1.0f, CurrentTimeRelative, 3.0), 8.0));
    // 격자 위이면 그다음 점이다.
    CHECK(Near(Next(info, Beat, 1.0f, CurrentTimeRelative, 8.0), 16.0));
    CHECK(Near(Next(info, Beat, 2.0f, CurrentTimeRelative, 3.0), 16.0));
    CHECK(Near(Next(info, Beat, 1.5f, CurrentTimeRelative, 3.0), 12.0));
    CHECK(Near(Next(info, Beat, 0.25f, CurrentTimeRelative, 3.0), 8.0));
    // 무한대·아주 큰 multiplier는 상한으로 자른다(정수 변환·반복이 끝난다).
    volatile float zero = 0.0f;
    CHECK(Near(Next(info, Beat, 1.0f / zero, CurrentTimeRelative, 3.0),
               8.0 + (MaxBeatMultiplier - 1.0) * 8.0));

    // BarRelative: bar 안 M번째(1부터), 지났으면 다음 bar. Bar는 multiplier와 무관하게 다음 bar.
    CHECK(Near(Next(info, Bar, 1.0f, BarRelative, 3.0), 32.0));
    CHECK(Near(Next(info, Bar, 4.0f, BarRelative, 3.0), 32.0));
    CHECK(Near(Next(info, Beat, 1.0f, BarRelative, 3.0), 32.0));
    CHECK(Near(Next(info, Beat, 3.0f, BarRelative, 3.0), 16.0));
    CHECK(Near(Next(info, Beat, 3.0f, BarRelative, 17.0), 48.0));
    // multiplier가 bar당 칸보다 크면 나머지 자리다(Beat×6 → 2번째 beat).
    CHECK(Near(Next(info, Beat, 6.0f, BarRelative, 3.0), 8.0));
    // bar당 칸이 정수가 아니다(4/4의 점4분 32/12): 다음 점 12, 첫 자리는 2칸마다.
    CHECK(Near(Next(info, DottedQuarterNote, 1.0f, BarRelative, 3.0), 24.0));
    // TransportRelative: 순번이 M − 1 (mod M)인 점(1부터 세어 M번째마다). Bar는 하나 적게 센다(UE).
    CHECK(Near(Next(info, Beat, 4.0f, TransportRelative, 3.0), 24.0));
    CHECK(Near(Next(info, Bar, 4.0f, TransportRelative, 3.0), 128.0));
    // bar보다 긴 길이의 BarRelative는 지금부터 세기다(3/4에 온음표).
    BeatTimeSignature threeFour;
    threeFour.beats = 3;
    const BeatSignatureInfo three = Signature(threeFour);
    CHECK(Near(Next(three, WholeNote, 1.0f, BarRelative, 3.0), 32.0));
    // 3/4의 2분음표(bar당 1.5칸).
    CHECK(Near(Next(three, HalfNote, 1.0f, BarRelative, 3.0), 16.0));
    CHECK(Next(info, None, 1.0f, BarRelative, 5.0) == 5.0);
}

// 복합 박자: Beat는 bar 안 pulse 순서(8, 8, 12)를 따른다.
TEST(Audio_BeatClock_PulseBoundaries) {
    const BeatSignatureInfo info = SevenEight();
    using enum BeatQuantization;
    using enum BeatReference;
    CHECK(Near(Next(info, Beat, 1.0f, CurrentTimeRelative, 1.0), 8.0));
    CHECK(Near(Next(info, Beat, 1.0f, CurrentTimeRelative, 17.0), 28.0));
    CHECK(Near(Next(info, Beat, 3.0f, CurrentTimeRelative, 1.0), 28.0));
    CHECK(Near(Next(info, Beat, 2.5f, CurrentTimeRelative, 1.0), 22.0));
    // bar를 넘는다: 7칸 = 온전한 bar 둘(56) 뒤 한 칸 더 → 8 + 56 + 8.
    CHECK(Near(Next(info, Beat, 8.0f, CurrentTimeRelative, 1.0), 72.0));
    CHECK(Near(Next(info, Beat, 3.0f, BarRelative, 1.0), 16.0));
    // TransportRelative(순번 ≡ 2 mod 3): t=1의 다음 점 순번 1 → 순번 2 = 16.
    CHECK(Near(Next(info, Beat, 3.0f, TransportRelative, 1.0), 16.0));
    CHECK(Near(Next(info, Beat, 3.0f, TransportRelative, 17.0), 44.0));
}

TEST(Audio_BeatClock_TransportAndAnchor) {
    const BeatSignatureInfo info = FourFour();
    BeatTransport transport = BeatTransportAt(info, 0.0);
    CHECK(transport.bars == 1 && transport.beat == 1 && transport.beatFraction == 0.0f);
    transport = BeatTransportAt(info, 36.0);
    CHECK(transport.bars == 2 && transport.beat == 1 && Near(transport.beatFraction, 0.5));
    const BeatSignatureInfo seven = SevenEight();
    transport = BeatTransportAt(seven, 20.0);
    CHECK(transport.bars == 1 && transport.beat == 3 && Near(transport.beatFraction, 1.0 / 3.0));
    transport = BeatTransportAt(seven, 8.0);
    CHECK(transport.beat == 2 && transport.beatFraction == 0.0f);
    transport = BeatTransportAt(seven, 27.0);
    CHECK(transport.beat == 3 && Near(transport.beatFraction, 11.0 / 12.0));

    // 박자표 기준점: bar 2(tick 32)부터 3/4.
    BeatTimeSignature threeFour;
    threeFour.beats = 3;
    BeatSignatureInfo three = Signature(threeFour);
    three.anchorTicks = 32.0;
    three.anchorBar = 1;
    transport = BeatTransportAt(three, 40.0);
    CHECK(transport.bars == 2 && transport.beat == 2);
    transport = BeatTransportAt(three, 56.0);
    CHECK(transport.bars == 3 && transport.beat == 1);
    CHECK(Near(Next(three, BeatQuantization::Bar, 1.0f, BeatReference::BarRelative, 40.0), 56.0));
    // 기준점 앞(옛 박자표 위치)이면 기준점을 첫 격자점으로 포함해 센다.
    CHECK(Near(Next(three, BeatQuantization::Bar, 1.0f, BeatReference::BarRelative, 20.0), 32.0));
    CHECK(Near(Next(three, BeatQuantization::Beat, 3.0f, BeatReference::BarRelative, 20.0), 48.0));
    CHECK(Near(Next(three, BeatQuantization::Beat, 2.0f, BeatReference::CurrentTimeRelative, 20.0),
               40.0));
    // 기준점의 전체 순번은 3(bar 1개 × 3칸)이라 TransportRelative ×4(순번 ≡ 3)는 기준점이다.
    CHECK(Near(Next(three, BeatQuantization::Beat, 4.0f, BeatReference::TransportRelative, 20.0),
               32.0));
    CHECK(Near(Next(three, BeatQuantization::Beat, 1.0f, BeatReference::CurrentTimeRelative, 41.0),
               48.0));
}

TEST(Audio_BeatClock_SegmentsAndFrames) {
    const BeatTempoSegment segment{1000, 4.0, 3000.0};
    CHECK(Near(BeatTicksAtFrame(segment, 4000), 5.0));
    CHECK(Near(BeatTicksAtFrame(segment, 500), 4.0));
    CHECK(BeatFrameAtTicks(segment, 4.5) == 2500);
    CHECK(BeatFrameAtTicks(segment, 3.0) == 1000);

    // frame 영역 경계: 반올림한 경계 frame에서 다시 찾아도 같은 경계이고(두 번 나오지 않음), 그
    // 다음 frame부터는 다음 경계다(빠지지 않음). 셋잇단은 frame에 딱 떨어지지 않는다.
    const BeatSignatureInfo info = FourFour();
    BeatBoundary triplet =
        Boundary(BeatQuantization::EighthNoteTriplet, 1.0f, BeatReference::CurrentTimeRelative);
    const BeatTempoSegment odd{0, 0.0, 1001.0};
    const uint64 frame = NextBoundaryFrame(odd, info, triplet, 1, false);
    CHECK(frame == BeatFrameAtTicks(odd, 8.0 / 3.0));
    CHECK(NextBoundaryFrame(odd, info, triplet, frame, false) == frame);
    const uint64 second = NextBoundaryFrame(odd, info, triplet, frame + 1, false);
    CHECK(second == BeatFrameAtTicks(odd, 16.0 / 3.0));

    // 아주 긴 transport(약 7일 — 1e7 tick)에서도 경계 frame이 정확하다.
    const BeatTempoSegment longRun{0, 0.0, 3000.0};
    const uint64 farFrame = BeatFrameAtTicks(longRun, 1e7);
    BeatBoundary beat = Boundary(BeatQuantization::Beat, 1.0f, BeatReference::CurrentTimeRelative);
    CHECK(NextBoundaryFrame(longRun, info, beat, farFrame, false) == farFrame);
    CHECK(NextBoundaryFrame(longRun, info, beat, farFrame + 1, false) == farFrame + 8 * 3000);
}

} // namespace beat_clock_math_tests_file
