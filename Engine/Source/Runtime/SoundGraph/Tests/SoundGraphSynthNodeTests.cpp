#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>

// AU10f6a3 노드 자원·Super Oscillator·Additive Synth 시험이다(Docs/Design/AudioSystem 3.57.38절):
// voice 하나 사인 × 0.707, voice 배치(detune 0이면 반대 위상 짝이 지운다), Stereo Width 0은 L = R,
// limiter는 봉우리를 줄인다(자원 — 인스턴스 생성·Reset·놓기), Additive 부분음·빈 pan = 가운데·
// 위상 바꾸기.
namespace sound_graph_synth_node_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr float Kilohertz = 1000.0f;
// 1 kHz 사인 1/4 주기(48 kHz)다.
constexpr uint32 QuarterFrame = 12;
constexpr float PreGain = 0.707f;
constexpr float CenterGain = 0.70710678f;
constexpr float Tolerance = 1.0e-3f;
// Super Oscillator 핀이다.
constexpr uint32 LimitIn = 1;
constexpr uint32 FrequencyIn = 2;
constexpr uint32 DetuneIn = 4;
constexpr uint32 WidthIn = 9;

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

SoundNodeSettings Super(int32 voices, int32 shape, int32 stereo) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = voices;
    settings.ints[1] = shape;
    settings.ints[2] = stereo;
    return settings;
}

float Peak(const float* samples) noexcept {
    float peak = 0.0f;
    for (uint32 frame = 0; frame < Block; ++frame) {
        peak = math::Abs(samples[frame]) > peak ? math::Abs(samples[frame]) : peak;
    }

    return peak;
}

} // namespace

// voice 하나는 사인 × 0.707, detune 0의 셋은 반대 위상 짝이 지워 voice 0만 남는다.
TEST(SoundGraph_SuperOscillatorVoices) {
    const int32 counts[] = {1, 3};
    for (const int32 voices : counts) {
        NodeHarness super("Sound.SuperOscillator", Super(voices, 0, 0));
        super.SetBool(LimitIn, false);
        super.SetFloat(FrequencyIn, Kilohertz);
        super.SetFloat(DetuneIn, 0.0f);
        super.Run();
        CHECK(Near(super.AudioOut(0)[QuarterFrame], PreGain));
    }
}

// Stereo Width 0은 모든 voice가 가운데라 L = R(등전력 0.707배)이다.
TEST(SoundGraph_SuperOscillatorStereo) {
    NodeHarness super("Sound.SuperOscillator", Super(5, 1, 1));
    super.SetBool(LimitIn, false);
    super.SetFloat(FrequencyIn, Kilohertz);
    super.SetFloat(WidthIn, 0.0f);
    super.Run();
    bool same = true;
    for (uint32 frame = 0; frame < Block; ++frame) {
        same = same && Near(super.AudioOut(0)[frame], super.AudioOut(1)[frame]);
    }

    CHECK(same);
}

// limiter(노드 자원)는 voice 16의 봉우리를 줄인다. 인스턴스가 자원을 만들고 Reset 뒤에도 쓰고
// 놓는다.
TEST(SoundGraph_SuperOscillatorLimiterResource) {
    SystemAllocator allocator;
    const auto render = [&](bool limit) noexcept {
        SoundGraphBuilder builder(allocator);
        const uint32 super = builder.AddNode("Sound.SuperOscillator", Super(16, 1, 0)).Value();
        const bool ok = builder.SetDefault(super, LimitIn, SoundValue::Bool(limit)).IsOk() &&
                        builder.SetDefault(super, DetuneIn, SoundValue::Float(0.0f)).IsOk() &&
                        builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                        builder.ConnectOutput(0, super, 0).IsOk();
        SoundGraphBuildError error;
        auto built = builder.Build(allocator, error);
        if (!ok || !built) {
            return -1.0f;
        }

        auto instance =
            SoundGraphInstance::TryCreate(built.Value(), SoundNodeEnvironment{}, allocator);
        if (!instance) {
            return -1.0f;
        }

        float peak = 0.0f;
        for (uint32 block = 0; block < 40; ++block) {
            instance.Value()->RenderBlock();
            peak = Peak(instance.Value()->Output(0));
        }

        instance.Value()->Reset();
        instance.Value()->RenderBlock();
        return peak;
    };

    const float open = render(false);
    const float limited = render(true);
    CHECK(open > 1.0f);
    CHECK(limited > 0.0f && limited < open * 0.5f);
}

// Additive: 부분음 1·2(진폭 1·0.5), 빈 pan은 가운데(UE는 +3 dB — 고침), 위상 바꾸기.
TEST(SoundGraph_AdditiveSynth) {
    const float harmonics[] = {1.0f, 2.0f};
    const float amplitudes[] = {1.0f, 0.5f};
    const float phases[] = {90.0f};
    NodeHarness additive("Sound.AdditiveSynth", SoundNodeSettings{});
    additive.SetFloat(0, Kilohertz);
    additive.SetArray(1, SoundArrayView{harmonics, 2});
    additive.SetArray(2, SoundArrayView{amplitudes, 2});
    additive.Run();
    CHECK(Near(additive.AudioOut(0)[QuarterFrame], CenterGain));
    CHECK(Near(additive.AudioOut(1)[QuarterFrame], CenterGain));
    additive.SetArray(3, SoundArrayView{phases, 1});
    additive.Run();
    // 두 부분음 모두 90°에서 다시: frame 0 = 0.707 × (1 + 0.5).
    CHECK(Near(additive.AudioOut(0)[0], CenterGain * 1.5f));
}

} // namespace sound_graph_synth_node_tests_file
