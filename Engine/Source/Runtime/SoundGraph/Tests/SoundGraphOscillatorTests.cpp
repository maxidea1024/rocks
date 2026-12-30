#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f6a1 오실레이터·LFO 시험이다(Docs/Design/AudioSystem 3.57.36절 — UE 5.8 의미, 결함 고침):
// 모양별 값·극성(Sine 네 생성기, Saw, Square 펄스 폭 극성, Triangle), 음수 주파수 감기, 단극, Phase
// Offset, Sync(frame 정확), glide, Enabled, FM, LFO 블록 값·Shape·Min·Max·Sync.
namespace sound_graph_oscillator_tests_file {

using namespace sound_node_harness;

namespace {

constexpr double Rate = static_cast<double>(audio::DefaultMixSampleRate);
constexpr uint32 Block = SoundGraphBlockFrames;
// 1 kHz 사인에서 1/4 주기 frame(48 kHz에서 12)이다.
constexpr float Kilohertz = 1000.0f;
constexpr uint32 QuarterFrame = 12;
constexpr float Tolerance = 1.0e-4f;
// 오실레이터 핀이다.
constexpr uint32 EnabledIn = 0;
constexpr uint32 BipolarIn = 1;
constexpr uint32 FrequencyIn = 2;
constexpr uint32 ModulationIn = 3;
constexpr uint32 SyncIn = 4;
constexpr uint32 PhaseOffsetIn = 5;
constexpr uint32 GlideIn = 6;
constexpr uint32 PulseWidthIn = 7;
// LFO 핀이다.
constexpr uint32 LfoShapeIn = 1;
constexpr uint32 LfoMinIn = 2;
constexpr uint32 LfoMaxIn = 3;
constexpr uint32 LfoSyncIn = 4;

SoundNodeSettings Osc(int32 shape, int32 generator) noexcept {
    return Ints(shape, generator);
}

bool Near(float actual, double expected, float tolerance = Tolerance) noexcept {
    return math::Abs(static_cast<double>(actual) - expected) <= tolerance;
}

} // namespace

// Sine 네 생성기는 같은 극성의 sin(2πp)이다(Bhaskara는 근사, 표는 선형 보간).
TEST(SoundGraph_OscillatorSine) {
    for (int32 generator = 0; generator <= 3; ++generator) {
        NodeHarness osc("Sound.Oscillator", Osc(0, generator));
        osc.SetFloat(FrequencyIn, Kilohertz);
        osc.Run();
        const float tolerance = generator == 2 ? 2.0e-3f : Tolerance;
        CHECK(Near(osc.AudioOut(0)[0], 0.0, tolerance));
        CHECK(Near(osc.AudioOut(0)[QuarterFrame], 1.0, tolerance));
        CHECK(Near(osc.AudioOut(0)[QuarterFrame * 3], -1.0, tolerance));
        CHECK(Near(osc.AudioOut(0)[5], math::Sin(2.0 * 3.14159265358979 * 5.0 * Kilohertz / Rate),
                   tolerance));
    }
}

// Saw Trivial 2p − 1, Triangle은 0에서 올라가고, Square는 두 생성기 모두 +1 비율 = PW다.
TEST(SoundGraph_OscillatorShapes) {
    NodeHarness saw("Sound.Oscillator", Osc(1, 1));
    saw.SetFloat(FrequencyIn, Kilohertz);
    saw.Run();
    CHECK(Near(saw.AudioOut(0)[0], -1.0));
    CHECK(Near(saw.AudioOut(0)[QuarterFrame], -0.5));

    NodeHarness triangle("Sound.Oscillator", Osc(3, 0));
    triangle.SetFloat(FrequencyIn, Kilohertz);
    triangle.Run();
    CHECK(Near(triangle.AudioOut(0)[0], 0.0));
    CHECK(Near(triangle.AudioOut(0)[QuarterFrame], 1.0));
    CHECK(Near(triangle.AudioOut(0)[QuarterFrame * 3], -1.0));

    for (int32 generator = 0; generator <= 1; ++generator) {
        NodeHarness square("Sound.Oscillator", Osc(2, generator));
        square.SetFloat(FrequencyIn, Kilohertz);
        square.SetFloat(PulseWidthIn, 0.25f);
        square.Run();
        // 한 주기 48 frame: 36 frame −1 뒤 12 frame +1(가장자리 보정 frame은 뺀다).
        CHECK(Near(square.AudioOut(0)[18], -1.0, 1.0e-3f));
        CHECK(Near(square.AudioOut(0)[42], 1.0, 1.0e-3f));
    }
}

// 음수 주파수에서도 위상이 감긴다(UE는 Saw가 끝없이 커진다 — 고침). 단극은 [0, 1]이다.
TEST(SoundGraph_OscillatorWrapAndUnipolar) {
    NodeHarness saw("Sound.Oscillator", Osc(1, 1));
    saw.SetFloat(FrequencyIn, -Kilohertz);
    bool bounded = true;
    for (uint32 block = 0; block < 4; ++block) {
        saw.Run();
        for (uint32 frame = 0; frame < Block; ++frame) {
            bounded = bounded && saw.AudioOut(0)[frame] >= -1.0f && saw.AudioOut(0)[frame] <= 1.0f;
        }
    }

    CHECK(bounded);

    NodeHarness unipolar("Sound.Oscillator", Osc(0, 1));
    unipolar.SetFloat(FrequencyIn, Kilohertz);
    unipolar.SetBool(BipolarIn, false);
    unipolar.Run();
    CHECK(Near(unipolar.AudioOut(0)[0], 0.5));
    CHECK(Near(unipolar.AudioOut(0)[QuarterFrame * 3], 0.0));
}

// Phase Offset(도)은 처음과 Sync 때 위상이다. Sync는 frame 정확하다.
TEST(SoundGraph_OscillatorPhaseAndSync) {
    NodeHarness osc("Sound.Oscillator", Osc(0, 1));
    osc.SetFloat(FrequencyIn, Kilohertz);
    osc.SetFloat(PhaseOffsetIn, 90.0f);
    osc.TriggerIn(SyncIn).Add(100);
    osc.Run();
    CHECK(Near(osc.AudioOut(0)[0], 1.0));
    CHECK(Near(osc.AudioOut(0)[100], 1.0));
    CHECK(Near(osc.AudioOut(0)[100 + QuarterFrame], 0.0));
}

// glide는 주파수를 표본마다 목표로 옮긴다(Saw 기울기가 옛 값과 새 값 사이). Sync는 glide를
// 지우지 않는다. Enabled 거짓은 0이다. FM은 Hz로 더한다.
TEST(SoundGraph_OscillatorGlideEnableModulation) {
    NodeHarness saw("Sound.Oscillator", Osc(1, 1));
    saw.SetFloat(FrequencyIn, Kilohertz);
    saw.Run();
    saw.SetFloat(FrequencyIn, Kilohertz * 2.0f);
    saw.SetFloat(GlideIn, 0.5f);
    saw.TriggerIn(SyncIn).Add(0);
    saw.Run();
    const double step = static_cast<double>(saw.AudioOut(0)[2]) - saw.AudioOut(0)[1];
    CHECK(step > 2.0 * Kilohertz / Rate && step < 2.0 * 2.0 * Kilohertz / Rate);

    NodeHarness off("Sound.Oscillator", Osc(0, 1));
    off.SetFloat(FrequencyIn, Kilohertz);
    off.SetBool(EnabledIn, false);
    off.Run();
    CHECK(off.AudioOut(0)[QuarterFrame] == 0.0f);

    NodeHarness modulated("Sound.Oscillator", Osc(0, 1));
    modulated.SetFloat(FrequencyIn, 0.0f);
    for (uint32 frame = 0; frame < Block; ++frame) {
        modulated.AudioIn(ModulationIn)[frame] = Kilohertz;
    }

    modulated.Run();
    CHECK(Near(modulated.AudioOut(0)[QuarterFrame], 1.0));
}

// LFO: 블록 값, Min·Max 대응, Shape(Int — UE 순서, 범위 밖은 자른다), Sync는 블록 시작에.
TEST(SoundGraph_Lfo) {
    NodeHarness lfo("Sound.Lfo", SoundNodeSettings{});
    lfo.SetFloat(LfoMinIn, 0.0f);
    lfo.SetFloat(LfoMaxIn, 1.0f);
    lfo.Run();
    CHECK(Near(lfo.FloatOut(0), 0.5));
    lfo.Run();
    CHECK(lfo.FloatOut(0) > 0.5f);
    lfo.TriggerIn(LfoSyncIn).Add(10);
    lfo.Run();
    CHECK(Near(lfo.FloatOut(0), 0.5));

    NodeHarness square("Sound.Lfo", SoundNodeSettings{});
    square.SetInt(LfoShapeIn, 99);
    square.Run();
    square.Run();
    // Shape 99 → 마지막(Square): 위상 0은 PolyBLEP 가장자리(UE 같음), 다음 블록은 −1 쪽(Min −1).
    CHECK(Near(square.FloatOut(0), -1.0, 0.1f));
}

} // namespace sound_graph_oscillator_tests_file
