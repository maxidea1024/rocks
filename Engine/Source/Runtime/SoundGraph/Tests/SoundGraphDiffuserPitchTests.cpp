#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f6e1 시험이다(Docs/Design/AudioSystem 3.57.42절): Diffuser all-pass 식·에너지 보존·Depth를
// 블록마다, Delay Pitch Shift 음높이 그대로 L/2 지연·+12 반음 한 옥타브, Subharmonizer 분주(S + 1·
// 2^S)·조용한 입력은 조용함.
namespace sound_graph_diffuser_pitch_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr double Rate = static_cast<double>(audio::DefaultMixSampleRate);
constexpr double TwoPi = 2.0 * 3.14159265358979323846;
// 48 kHz의 첫 all-pass 지연(5.3125 ms → 255 frame)이다.
constexpr uint32 FirstDiffuserDelay = 255;

// node에 blocks개를 돌린다. 입력은 frame 0 impulse(impulse가 참) 또는 frequency 사인이다.
void RunNode(NodeHarness& node, uint32 blocks, bool impulse, double frequency, float amplitude,
             float* output) noexcept {
    for (uint32 block = 0; block < blocks; ++block) {
        for (uint32 frame = 0; frame < Block; ++frame) {
            const uint32 at = block * Block + frame;
            node.AudioIn(0)[frame] =
                impulse ? (at == 0 ? amplitude : 0.0f)
                        : amplitude * static_cast<float>(math::Sin(TwoPi * frequency * at / Rate));
        }

        node.Run();
        for (uint32 frame = 0; frame < Block; ++frame) {
            output[block * Block + frame] = node.AudioOut(0)[frame];
        }
    }
}

uint32 Crossings(const float* samples, uint32 from, uint32 frames) noexcept {
    uint32 count = 0;
    for (uint32 frame = from + 1; frame < from + frames; ++frame) {
        if ((samples[frame - 1] > 0.0f) != (samples[frame] > 0.0f)) {
            ++count;
        }
    }

    return count;
}

} // namespace

// Depth 1·g 0.5: y[0] = −g, y[D] = −g·g + 1 = 0.75(w[D] = g), 그 사이는 0이다.
TEST(SoundGraph_DiffuserAllPass) {
    constexpr uint32 Blocks = 2;
    NodeHarness node("Sound.Diffuser", SoundNodeSettings{});
    node.SetInt(1, 1);
    node.SetFloat(2, 0.5f);
    float output[Blocks * Block];
    RunNode(node, Blocks, true, 0.0, 1.0f, output);
    CHECK(math::Abs(output[0] + 0.5f) < 1.0e-6f);
    CHECK(math::Abs(output[FirstDiffuserDelay] - 0.75f) < 1.0e-6f);
    for (uint32 frame = 1; frame < FirstDiffuserDelay; ++frame) {
        CHECK(output[frame] == 0.0f);
    }
}

// all-pass 사슬은 에너지를 보존한다(Depth 6, 기본 g — impulse 응답 제곱 합 ≈ 1). Depth는 블록마다
// 읽는다(1 → 6, 늘어난 필터는 빈 상태).
TEST(SoundGraph_DiffuserEnergyAndDepth) {
    constexpr uint32 Blocks = 400;
    NodeHarness node("Sound.Diffuser", SoundNodeSettings{});
    node.SetInt(1, 6);
    static float output[Blocks * Block];
    RunNode(node, Blocks, true, 0.0, 1.0f, output);
    double energy = 0.0;
    for (uint32 frame = 0; frame < Blocks * Block; ++frame) {
        energy += static_cast<double>(output[frame]) * output[frame];
    }

    CHECK(math::Abs(energy - 1.0) < 1.0e-3);

    NodeHarness grow("Sound.Diffuser", SoundNodeSettings{});
    grow.SetInt(1, 1);
    float first[Block];
    RunNode(grow, 1, true, 0.0, 1.0f, first);
    grow.SetInt(1, 99);
    for (uint32 frame = 0; frame < Block; ++frame) {
        grow.AudioIn(0)[frame] = 0.0f;
    }

    grow.Run();
    CHECK(math::Abs(grow.AudioOut(0)[0]) < 1.0f);
}

// 음높이 그대로면 위상이 0에 멈춰 Delay Length/2(15 ms = 720 frame) 지연·이득 1이다.
TEST(SoundGraph_DelayPitchShiftUnity) {
    constexpr uint32 Blocks = 4;
    NodeHarness node("Sound.DelayPitchShift", SoundNodeSettings{});
    float output[Blocks * Block];
    RunNode(node, Blocks, true, 0.0, 1.0f, output);
    for (uint32 frame = 0; frame < Blocks * Block; ++frame) {
        CHECK(math::Abs(output[frame] - (frame == 720 ? 1.0f : 0.0f)) < 1.0e-6f);
    }
}

// +12 반음은 한 옥타브: 375 Hz → 750 Hz(100 ms에 영점 교차 약 150).
TEST(SoundGraph_DelayPitchShiftOctave) {
    constexpr uint32 Blocks = 30;
    NodeHarness node("Sound.DelayPitchShift", SoundNodeSettings{});
    node.SetFloat(1, 12.0f);
    float output[Blocks * Block];
    RunNode(node, Blocks, false, 375.0, 1.0f, output);
    const uint32 count = Crossings(output, 2400, 4800);
    CHECK(count > 120);
    CHECK(count < 180);
}

namespace {

uint32 SubharmonicCrossings(int32 subharmonic, bool octaver) noexcept {
    constexpr uint32 Blocks = 80;
    NodeHarness node("Sound.Subharmonizer", SoundNodeSettings{});
    node.SetFloat(1, 400.0f);
    node.SetInt(3, subharmonic);
    node.SetBool(4, octaver);
    static float output[Blocks * Block];
    RunNode(node, Blocks, false, 200.0, 0.5f, output);
    // 뒤 9600 frame(200 ms)를 센다.
    return Crossings(output, Blocks * Block - 9600, 9600);
}

} // namespace

// Subharmonic 모드 S = 1은 200 Hz → 100 Hz(200 ms 교차 약 40), S = 3은 /4 → 50 Hz(약 20), Octaver
// S = 2는 /4 → 50 Hz(약 20)다.
TEST(SoundGraph_SubharmonizerDivides) {
    const uint32 half = SubharmonicCrossings(1, false);
    CHECK(half >= 36 && half <= 44);
    const uint32 quarter = SubharmonicCrossings(3, false);
    CHECK(quarter >= 16 && quarter <= 24);
    const uint32 octave = SubharmonicCrossings(2, true);
    CHECK(octave >= 16 && octave <= 24);
}

// 조용한 입력은 엔벌로프가 0이라 조용하다.
TEST(SoundGraph_SubharmonizerSilent) {
    NodeHarness node("Sound.Subharmonizer", SoundNodeSettings{});
    float output[Block];
    RunNode(node, 1, false, 0.0, 0.0f, output);
    for (uint32 frame = 0; frame < Block; ++frame) {
        CHECK(output[frame] == 0.0f);
    }
}

} // namespace sound_graph_diffuser_pitch_tests_file
