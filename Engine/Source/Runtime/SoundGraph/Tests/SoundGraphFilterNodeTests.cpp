#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f6b1 필터 노드 시험이다(Docs/Design/AudioSystem 3.57.39절): One-Pole LP(DC 통과·기본
// 20 kHz에서도 거름 — bypass 없음)·HP(DC 제거), Biquad 저역이 고역을 줄인다, SVF LP·HP의 DC,
// Ladder DC 이득 1/(1 + K), Q → 대역폭.
namespace sound_graph_filter_node_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr uint32 SettleBlocks = 40;
constexpr float Dc = 0.1f;
constexpr double Rate = static_cast<double>(audio::DefaultMixSampleRate);

void FillDc(NodeHarness& node, uint32 pin) noexcept {
    for (uint32 frame = 0; frame < Block; ++frame) {
        node.AudioIn(pin)[frame] = Dc;
    }
}

void Settle(NodeHarness& node) noexcept {
    for (uint32 block = 0; block < SettleBlocks; ++block) {
        node.Run();
    }
}

double Rms(const float* samples) noexcept {
    double sum = 0.0;
    for (uint32 frame = 0; frame < Block; ++frame) {
        sum += static_cast<double>(samples[frame]) * samples[frame];
    }

    return math::Sqrt(sum / Block);
}

} // namespace

// One-Pole: LP는 DC를 통과시키되 기본 20 kHz에서도 첫 표본을 거르고(UE 노드 — bypass 없음), HP는
// DC를 없앤다.
TEST(SoundGraph_OnePoleFilters) {
    NodeHarness low("Sound.OnePoleLowPass", SoundNodeSettings{});
    FillDc(low, 0);
    low.Run();
    CHECK(low.AudioOut(0)[0] < Dc);
    Settle(low);
    CHECK(math::Abs(low.AudioOut(0)[Block - 1] - Dc) < 1.0e-5f);

    NodeHarness high("Sound.OnePoleHighPass", SoundNodeSettings{});
    high.SetFloat(1, 200.0f);
    FillDc(high, 0);
    Settle(high);
    CHECK(math::Abs(high.AudioOut(0)[Block - 1]) < 1.0e-4f);
}

// Biquad 저역(100 Hz)은 5 kHz 사인을 크게 줄인다. Type 범위 밖은 자른다.
TEST(SoundGraph_BiquadFilterNode) {
    NodeHarness biquad("Sound.BiquadFilter", SoundNodeSettings{});
    biquad.SetFloat(1, 100.0f);
    biquad.SetInt(4, 99);
    biquad.SetInt(4, 0);
    double input = 0.0;
    for (uint32 block = 0; block < SettleBlocks; ++block) {
        for (uint32 frame = 0; frame < Block; ++frame) {
            biquad.AudioIn(0)[frame] = static_cast<float>(
                math::Sin(2.0 * 3.14159265358979 * 5000.0 * (block * Block + frame) / Rate));
        }

        input = Rms(biquad.AudioIn(0));
        biquad.Run();
    }

    CHECK(Rms(biquad.AudioOut(0)) < input * 0.01);
}

// SVF: DC에서 LP는 입력, HP는 0으로 모인다.
TEST(SoundGraph_StateVariableFilterNode) {
    NodeHarness svf("Sound.StateVariableFilter", SoundNodeSettings{});
    svf.SetFloat(1, 1000.0f);
    FillDc(svf, 0);
    Settle(svf);
    CHECK(math::Abs(svf.AudioOut(0)[Block - 1] - Dc) < 1.0e-4f);
    CHECK(math::Abs(svf.AudioOut(1)[Block - 1]) < 1.0e-4f);
}

// Ladder: DC 이득은 1/(1 + K)(Resonance 1 → K 0.1)다.
TEST(SoundGraph_LadderFilterNode) {
    NodeHarness ladder("Sound.LadderFilter", SoundNodeSettings{});
    ladder.SetFloat(1, 1000.0f);
    FillDc(ladder, 0);
    Settle(ladder);
    CHECK(math::Abs(ladder.AudioOut(0)[Block - 1] - Dc / 1.1f) < 1.0e-3f);
}

// Q 0.7071은 대역폭 약 1.9 옥타브(UE Biquad 기본값 주석)다.
TEST(SoundGraph_QToBandwidthNode) {
    NodeHarness convert("Sound.QToBandwidth", SoundNodeSettings{});
    convert.SetFloat(0, 0.70710678f);
    convert.Run();
    CHECK(math::Abs(convert.FloatOut(0) - 1.9f) < 1.0e-2f);
}

} // namespace sound_graph_filter_node_tests_file
