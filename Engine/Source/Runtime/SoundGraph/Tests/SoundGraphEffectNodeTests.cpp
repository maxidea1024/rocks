#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f6c1 지연·변조 효과 시험이다(Docs/Design/AudioSystem 3.57.40절): Stereo Delay 비율·모드
// 셋의 되먹임 경로·Reset·최대 지연 속성, Flanger 지연·mix·블록 안 선형 지연(UE 계단 고침),
// Bitcrusher 양자화·표본 잡기, Ring Modulator 곱, WaveShaper 다섯 형식·Amount 하한·Bias.
namespace sound_graph_effect_node_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr double Rate = static_cast<double>(audio::DefaultMixSampleRate);
// 1 ms = 48 frame 지연이다.
constexpr double OneMillisecond = 0.001;
constexpr uint32 OneMillisecondFrames = 48;

void Silence(NodeHarness& node, uint32 pin) noexcept {
    for (uint32 frame = 0; frame < Block; ++frame) {
        node.AudioIn(pin)[frame] = 0.0f;
    }
}

bool Near(float actual, float expected, float tolerance = 1.0e-5f) noexcept {
    return math::Abs(actual - expected) < tolerance;
}

// Stereo Delay 핀 번호다.
constexpr uint32 StereoMode = 2;
constexpr uint32 StereoTime = 3;
constexpr uint32 StereoRatio = 4;
constexpr uint32 StereoFeedback = 7;
constexpr uint32 StereoReset = 8;

SoundNodeSettings StereoSettings(float maxSeconds = 0.0f) noexcept {
    SoundNodeSettings settings{};
    settings.floats[0] = maxSeconds;
    return settings;
}

void SetupStereoDelay(NodeHarness& node, int32 mode, float ratio, float feedback) noexcept {
    node.SetInt(StereoMode, mode);
    node.SetTime(StereoTime, OneMillisecond);
    node.SetFloat(StereoRatio, ratio);
    node.SetFloat(StereoFeedback, feedback);
    Silence(node, 0);
    Silence(node, 1);
}

} // namespace

// Normal: 왼쪽 지연 T(1 + r), 오른쪽 T(1 − r). wet 1·dry 0이라 출력은 지연된 입력뿐이다.
TEST(SoundGraph_StereoDelayRatio) {
    NodeHarness node("Sound.StereoDelay", StereoSettings());
    SetupStereoDelay(node, 0, 0.5f, 0.0f);
    node.AudioIn(0)[0] = 1.0f;
    node.AudioIn(1)[0] = 1.0f;
    node.Run();
    for (uint32 frame = 0; frame < Block; ++frame) {
        CHECK(Near(node.AudioOut(0)[frame], frame == 72 ? 1.0f : 0.0f));
        CHECK(Near(node.AudioOut(1)[frame], frame == 24 ? 1.0f : 0.0f));
    }
}

// 되먹임 없는 Ping Pong(= Cross)은 입력을 맞바꿔 넣는다.
TEST(SoundGraph_StereoDelayCrossInput) {
    NodeHarness node("Sound.StereoDelay", StereoSettings());
    SetupStereoDelay(node, 2, 0.0f, 0.0f);
    node.AudioIn(0)[0] = 1.0f;
    node.Run();
    CHECK(Near(node.AudioOut(1)[OneMillisecondFrames], 1.0f));
    for (uint32 frame = 0; frame < Block; ++frame) {
        CHECK(Near(node.AudioOut(0)[frame], 0.0f));
    }
}

// Ping Pong 되먹임은 맞은편 줄로 간다: 왼쪽 입력 → 오른쪽 48 → 왼쪽 96(0.5) → 오른쪽 144(0.25).
TEST(SoundGraph_StereoDelayPingPongFeedback) {
    NodeHarness node("Sound.StereoDelay", StereoSettings());
    SetupStereoDelay(node, 2, 0.0f, 0.5f);
    node.AudioIn(0)[0] = 1.0f;
    node.Run();
    CHECK(Near(node.AudioOut(1)[48], 1.0f));
    CHECK(Near(node.AudioOut(0)[96], 0.5f));
    CHECK(Near(node.AudioOut(1)[144], 0.25f));
    CHECK(Near(node.AudioOut(0)[192], 0.125f));
    CHECK(Near(node.AudioOut(1)[96], 0.0f));
}

// Cross 되먹임은 입력만 맞바꾸고 제 줄로 돈다: 오른쪽 48·96(0.5)·144(0.25), 왼쪽은 조용하다.
TEST(SoundGraph_StereoDelayCrossFeedback) {
    NodeHarness node("Sound.StereoDelay", StereoSettings());
    SetupStereoDelay(node, 1, 0.0f, 0.5f);
    node.AudioIn(0)[0] = 1.0f;
    node.Run();
    CHECK(Near(node.AudioOut(1)[48], 1.0f));
    CHECK(Near(node.AudioOut(1)[96], 0.5f));
    CHECK(Near(node.AudioOut(1)[144], 0.25f));
    for (uint32 frame = 0; frame < Block; ++frame) {
        CHECK(Near(node.AudioOut(0)[frame], 0.0f));
    }
}

// Normal 되먹임은 제 줄이다.
TEST(SoundGraph_StereoDelayNormalFeedback) {
    NodeHarness node("Sound.StereoDelay", StereoSettings());
    SetupStereoDelay(node, 0, 0.0f, 0.5f);
    node.AudioIn(0)[0] = 1.0f;
    node.Run();
    CHECK(Near(node.AudioOut(0)[48], 1.0f));
    CHECK(Near(node.AudioOut(0)[96], 0.5f));
    for (uint32 frame = 0; frame < Block; ++frame) {
        CHECK(Near(node.AudioOut(1)[frame], 0.0f));
    }
}

// Reset trigger는 블록 처음에 지연선을 비운다(블록 안 어느 frame이어도).
TEST(SoundGraph_StereoDelayReset) {
    NodeHarness node("Sound.StereoDelay", StereoSettings());
    SetupStereoDelay(node, 0, 0.0f, 0.0f);
    node.SetTime(StereoTime, 0.004);
    node.AudioIn(0)[Block - 1] = 1.0f;
    node.Run();
    node.AudioIn(0)[Block - 1] = 0.0f;
    node.TriggerIn(StereoReset).Add(100);
    node.Run();
    for (uint32 frame = 0; frame < Block; ++frame) {
        CHECK(Near(node.AudioOut(0)[frame], 0.0f));
    }
}

// 최대 지연 속성(floats[0])보다 긴 지연은 최대로 자른다(바로 — UE 묵은 ease 고침).
TEST(SoundGraph_StereoDelayMaxProperty) {
    NodeHarness node("Sound.StereoDelay", StereoSettings(0.002f));
    SetupStereoDelay(node, 0, 0.0f, 0.0f);
    node.SetTime(StereoTime, 1.0);
    node.AudioIn(0)[0] = 1.0f;
    node.Run();
    CHECK(Near(node.AudioOut(0)[96], 1.0f));
}

namespace {

// Flanger 핀 번호다.
constexpr uint32 FlangerRatePin = 1;
constexpr uint32 FlangerDepthPin = 2;
constexpr uint32 FlangerCenterPin = 3;
constexpr uint32 FlangerMixPin = 4;

} // namespace

// 깊이 0이면 중심 지연 고정: mix 1은 지연만, mix 0.5는 반반이다.
TEST(SoundGraph_FlangerFixedDelay) {
    NodeHarness wet("Sound.Flanger", SoundNodeSettings{});
    wet.SetFloat(FlangerDepthPin, 0.0f);
    wet.SetFloat(FlangerCenterPin, 1.0f);
    wet.SetFloat(FlangerMixPin, 1.0f);
    Silence(wet, 0);
    wet.AudioIn(0)[0] = 1.0f;
    wet.Run();
    for (uint32 frame = 0; frame < Block; ++frame) {
        CHECK(Near(wet.AudioOut(0)[frame], frame == OneMillisecondFrames ? 1.0f : 0.0f));
    }

    NodeHarness half("Sound.Flanger", SoundNodeSettings{});
    half.SetFloat(FlangerDepthPin, 0.0f);
    half.SetFloat(FlangerCenterPin, 1.0f);
    Silence(half, 0);
    half.AudioIn(0)[0] = 1.0f;
    half.Run();
    CHECK(Near(half.AudioOut(0)[0], 0.5f));
    CHECK(Near(half.AudioOut(0)[OneMillisecondFrames], 0.5f));
}

// 지연은 블록 안에서 선형으로 옮긴다: 경사 입력의 출력에 블록 경계 계단이 없다(UE는 6 ms ≈ 298
// frame 계단).
TEST(SoundGraph_FlangerSmoothDelay) {
    constexpr float Scale = 1.0e-4f;
    constexpr uint32 WarmBlocks = 4;
    NodeHarness flanger("Sound.Flanger", SoundNodeSettings{});
    flanger.SetFloat(FlangerRatePin, 0.0f);
    flanger.SetFloat(FlangerDepthPin, 10.0f);
    flanger.SetFloat(FlangerCenterPin, 10.0f);
    flanger.SetFloat(FlangerMixPin, 1.0f);
    float previous = 0.0f;
    float largest = 0.0f;
    for (uint32 block = 0; block < WarmBlocks + 2; ++block) {
        if (block == WarmBlocks) {
            flanger.SetFloat(FlangerRatePin, 20.0f);
        }

        for (uint32 frame = 0; frame < Block; ++frame) {
            flanger.AudioIn(0)[frame] = Scale * static_cast<float>(block * Block + frame);
        }

        flanger.Run();
        for (uint32 frame = 0; frame < Block; ++frame) {
            const float value = flanger.AudioOut(0)[frame];
            if (block >= WarmBlocks) {
                const float step = math::Abs(value - previous);
                largest = step > largest ? step : largest;
            }

            previous = value;
        }
    }

    CHECK(largest < 2.0f * Scale);
    CHECK(largest > 0.0f);
}

// Bitcrusher: 1 bit는 step 0.5 반올림(mid-tread), rate/4이면 첫 frame부터 넷마다 잡는다.
TEST(SoundGraph_BitcrusherQuantizeAndHold) {
    NodeHarness crusher("Sound.Bitcrusher", SoundNodeSettings{});
    crusher.SetFloat(1, static_cast<float>(Rate));
    crusher.SetFloat(2, 1.0f);
    const float inputs[] = {0.3f, 0.2f, -0.3f, -0.2f, 0.8f};
    const float expected[] = {0.5f, 0.0f, -0.5f, 0.0f, 1.0f};
    Silence(crusher, 0);
    for (uint32 index = 0; index < 5; ++index) {
        crusher.AudioIn(0)[index] = inputs[index];
    }

    crusher.Run();
    for (uint32 index = 0; index < 5; ++index) {
        CHECK(Near(crusher.AudioOut(0)[index], expected[index]));
    }

    NodeHarness held("Sound.Bitcrusher", SoundNodeSettings{});
    held.SetFloat(1, static_cast<float>(Rate / 4.0));
    held.SetFloat(2, 8.0f);
    for (uint32 frame = 0; frame < Block; ++frame) {
        held.AudioIn(0)[frame] = static_cast<float>(frame) / static_cast<float>(Block);
    }

    held.Run();
    const float step = 1.0f / 256.0f;
    for (uint32 frame = 0; frame < 12; ++frame) {
        const uint32 sampled = frame < 3 ? 0 : (frame < 7 ? 3 : (frame < 11 ? 7 : 11));
        const float value = static_cast<float>(sampled) / static_cast<float>(Block);
        CHECK(Near(held.AudioOut(0)[frame],
                   step * static_cast<float>(math::Floor(value / step + 0.5f))));
    }
}

TEST(SoundGraph_RingModMultiplies) {
    NodeHarness ring("Sound.RingMod", SoundNodeSettings{});
    for (uint32 frame = 0; frame < Block; ++frame) {
        ring.AudioIn(0)[frame] = 0.5f;
        ring.AudioIn(1)[frame] = frame % 2 == 0 ? 1.0f : -0.25f;
    }

    ring.Run();
    CHECK(Near(ring.AudioOut(0)[0], 0.5f));
    CHECK(Near(ring.AudioOut(0)[1], -0.125f));
}

namespace {

float Shape(int32 type, float input, float amount, float bias, float gain) noexcept {
    NodeHarness shaper("Sound.WaveShaper", SoundNodeSettings{});
    shaper.SetFloat(1, amount);
    shaper.SetFloat(2, bias);
    shaper.SetFloat(3, gain);
    shaper.SetInt(4, type);
    shaper.AudioIn(0)[0] = input;
    shaper.Run();
    return shaper.AudioOut(0)[0];
}

} // namespace

// WaveShaper 다섯 형식(UE 식), Amount는 1 아래로 못 줄인다, Bias는 Amount 앞, 범위 밖 형식은
// 자른다.
TEST(SoundGraph_WaveShaperTypes) {
    CHECK(Near(Shape(0, 1.0f, 1.0f, 0.0f, 1.0f), static_cast<float>(math::Sin(1.0)), 2.0e-3f));
    CHECK(Near(Shape(0, 1.0f, 2.0f, 0.0f, 1.0f), 1.0f));
    CHECK(Near(Shape(1, 1.0f, 1.0f, 0.0f, 1.0f), 1.0f));
    CHECK(Near(Shape(1, 0.5f, 1.0f, 0.0f, 1.0f),
               static_cast<float>(math::Atan(0.5) / math::Atan(1.0))));
    CHECK(Near(Shape(2, 1.0f, 1.0f, 0.0f, 2.0f), 2.0f));
    CHECK(Near(Shape(3, 0.5f, 1.0f, 0.0f, 1.0f), 0.5f - 0.125f / 3.0f));
    CHECK(Near(Shape(3, 2.0f, 1.0f, 0.0f, 1.0f), 2.0f / 3.0f));
    CHECK(Near(Shape(4, 0.3f, 2.0f, 0.0f, 0.5f), 0.3f));
    CHECK(Near(Shape(4, 0.8f, 2.0f, 0.0f, 0.5f), 0.5f));
    CHECK(Near(Shape(4, 0.8f, 0.5f, 0.0f, 1.0f), 0.8f));
    CHECK(Near(Shape(4, 0.3f, 1.0f, 0.1f, 1.0f), 0.4f));
    CHECK(Near(Shape(99, -3.0f, 1.0f, 0.0f, 1.0f), -1.0f));
}

} // namespace sound_graph_effect_node_tests_file
