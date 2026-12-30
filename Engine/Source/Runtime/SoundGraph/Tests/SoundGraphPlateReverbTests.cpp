#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f6e2 Plate Reverb 시험이다(Docs/Design/AudioSystem 3.57.42절): impulse가 두 채널에 서로 다른
// 꼬리를 남긴다, wet 0·dry 1은 입력 그대로, Bypass는 입력 그대로이고 켜질 때 꼬리를 비운다,
// pre-delay 1000 ms(버스 효과 상한 100 ms 넘음)는 그만큼 조용하다, Gain은 0 dB 위를 자른다.
namespace sound_graph_plate_reverb_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;

constexpr uint32 BypassPin = 0;
constexpr uint32 LeftPin = 1;
constexpr uint32 RightPin = 2;
constexpr uint32 DryPin = 3;
constexpr uint32 WetPin = 4;
constexpr uint32 DelayPin = 5;
constexpr uint32 GainPin = 6;

// 한 블록: 두 입력에 frame 0 impulse(impulse가 참)·없음, 출력 두 칸을 모은다.
void RunPlate(NodeHarness& node, bool impulse, float* left, float* right) noexcept {
    for (uint32 frame = 0; frame < Block; ++frame) {
        const float value = impulse && frame == 0 ? 1.0f : 0.0f;
        node.AudioIn(LeftPin)[frame] = value;
        node.AudioIn(RightPin)[frame] = value;
    }

    node.Run();
    for (uint32 frame = 0; frame < Block; ++frame) {
        left[frame] = node.AudioOut(0)[frame];
        right[frame] = node.AudioOut(1)[frame];
    }
}

} // namespace

// wet 1·dry 0: impulse 뒤 두 채널에 꼬리가 남고 서로 다르다.
TEST(SoundGraph_PlateReverbTail) {
    constexpr uint32 Blocks = 60;
    NodeHarness node("Sound.PlateReverb", SoundNodeSettings{}, 0, 0, true);
    node.SetFloat(DryPin, 0.0f);
    double leftEnergy = 0.0;
    double rightEnergy = 0.0;
    double difference = 0.0;
    float left[Block];
    float right[Block];
    for (uint32 block = 0; block < Blocks; ++block) {
        RunPlate(node, block == 0, left, right);
        for (uint32 frame = 0; frame < Block; ++frame) {
            leftEnergy += static_cast<double>(left[frame]) * left[frame];
            rightEnergy += static_cast<double>(right[frame]) * right[frame];
            difference += math::Abs(static_cast<double>(left[frame]) - right[frame]);
        }
    }

    CHECK(leftEnergy > 1.0e-4);
    CHECK(rightEnergy > 1.0e-4);
    CHECK(difference > 1.0e-3);
}

// wet 0·dry 1이면 리버브 입력이 0이라 출력은 입력 그대로다.
TEST(SoundGraph_PlateReverbDryOnly) {
    NodeHarness node("Sound.PlateReverb", SoundNodeSettings{}, 0, 0, true);
    node.SetFloat(WetPin, 0.0f);
    float left[Block];
    float right[Block];
    for (uint32 block = 0; block < 4; ++block) {
        RunPlate(node, block == 0, left, right);
        for (uint32 frame = 0; frame < Block; ++frame) {
            const float expected = block == 0 && frame == 0 ? 1.0f : 0.0f;
            CHECK(left[frame] == expected);
            CHECK(right[frame] == expected);
        }
    }
}

// Bypass는 입력 그대로이고, 켜지는 블록에 꼬리를 비운다(다시 끄면 조용하다).
TEST(SoundGraph_PlateReverbBypassFlushes) {
    NodeHarness node("Sound.PlateReverb", SoundNodeSettings{}, 0, 0, true);
    node.SetFloat(DryPin, 0.0f);
    float left[Block];
    float right[Block];
    for (uint32 block = 0; block < 10; ++block) {
        RunPlate(node, block == 0, left, right);
    }

    node.SetBool(BypassPin, true);
    RunPlate(node, true, left, right);
    CHECK(left[0] == 1.0f);
    CHECK(right[0] == 1.0f);
    CHECK(left[1] == 0.0f);
    node.SetBool(BypassPin, false);
    RunPlate(node, false, left, right);
    for (uint32 frame = 0; frame < Block; ++frame) {
        CHECK(left[frame] == 0.0f);
        CHECK(right[frame] == 0.0f);
    }
}

// pre-delay 1000 ms(48000 frame — 버스 효과 상한 100 ms를 넘는다): 그 전에는 조용하고 뒤에 꼬리가
// 나온다.
TEST(SoundGraph_PlateReverbLongPreDelay) {
    constexpr uint32 Blocks = 230;
    constexpr uint32 PreDelayFrames = 48000;
    NodeHarness node("Sound.PlateReverb", SoundNodeSettings{}, 0, 0, true);
    node.SetFloat(DryPin, 0.0f);
    node.SetFloat(DelayPin, 1000.0f);
    float left[Block];
    float right[Block];
    double early = 0.0;
    double late = 0.0;
    for (uint32 block = 0; block < Blocks; ++block) {
        RunPlate(node, block == 0, left, right);
        for (uint32 frame = 0; frame < Block; ++frame) {
            const double energy = static_cast<double>(left[frame]) * left[frame] +
                                  static_cast<double>(right[frame]) * right[frame];
            (block * Block + frame < PreDelayFrames ? early : late) += energy;
        }
    }

    CHECK(early == 0.0);
    CHECK(late > 1.0e-6);
}

// Gain은 0 dB 위를 자른다(UE ClampSettings): +12 dB와 0 dB 출력이 같다.
TEST(SoundGraph_PlateReverbGainCeiling) {
    NodeHarness unity("Sound.PlateReverb", SoundNodeSettings{}, 0, 0, true);
    NodeHarness loud("Sound.PlateReverb", SoundNodeSettings{}, 0, 0, true);
    unity.SetFloat(DryPin, 0.0f);
    loud.SetFloat(DryPin, 0.0f);
    loud.SetFloat(GainPin, 12.0f);
    float left[Block];
    float right[Block];
    float otherLeft[Block];
    float otherRight[Block];
    for (uint32 block = 0; block < 20; ++block) {
        RunPlate(unity, block == 0, left, right);
        RunPlate(loud, block == 0, otherLeft, otherRight);
        for (uint32 frame = 0; frame < Block; ++frame) {
            CHECK(left[frame] == otherLeft[frame]);
            CHECK(right[frame] == otherRight[frame]);
        }
    }
}

} // namespace sound_graph_plate_reverb_tests_file
