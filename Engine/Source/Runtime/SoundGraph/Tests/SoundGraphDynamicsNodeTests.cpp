#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AU10f6d dynamics 노드 시험이다(Docs/Design/AudioSystem 3.57.41절): Compressor는 큰 신호를 줄이고
// Gain Envelope은 곱한 이득, wet·dry가 lookahead만큼 같이 늦다(UE 1 frame 어긋남 고침), Bypass도
// 같은 지연·이득 1(UE 지연 없음·0 — 고침), Analog Mode가 처리기에 닿는다(UE 무시 — 고침),
// 사이드체인 변형, Limiter는 봉우리를 문턱 아래로·고정 10 ms 지연·Input Gain ±96 dB.
namespace sound_graph_dynamics_node_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
// 10 ms lookahead = 480 frame(48 kHz)이다.
constexpr uint32 LookaheadFrames = 480;
constexpr uint32 SettleBlocks = 40;

// Compressor 핀 번호(사이드체인 없음)다.
constexpr uint32 BypassPin = 0;
constexpr uint32 AudioPin = 1;
constexpr uint32 RatioPin = 2;
constexpr uint32 ThresholdPin = 3;
constexpr uint32 AttackPin = 4;
constexpr uint32 AnalogPin = 9;
constexpr uint32 MixPin = 11;

SoundNodeSettings CompressorSettings(int32 sidechain) noexcept {
    SoundNodeSettings settings{};
    settings.ints[0] = sidechain;
    return settings;
}

// impulse 하나(frame 0, 크기 amplitude)를 넣고 처음 블록 둘의 출력을 모은다.
void RunImpulse(NodeHarness& node, uint32 audioPin, float amplitude, float* output,
                float* envelope) noexcept {
    for (uint32 block = 0; block < 2; ++block) {
        for (uint32 frame = 0; frame < Block; ++frame) {
            node.AudioIn(audioPin)[frame] = block == 0 && frame == 0 ? amplitude : 0.0f;
        }

        node.Run();
        for (uint32 frame = 0; frame < Block; ++frame) {
            output[block * Block + frame] = node.AudioOut(0)[frame];
            if (envelope != nullptr) {
                envelope[block * Block + frame] = node.AudioOut(1)[frame];
            }
        }
    }
}

void FillSquare(NodeHarness& node, uint32 pin, float amplitude) noexcept {
    for (uint32 frame = 0; frame < Block; ++frame) {
        node.AudioIn(pin)[frame] = frame % 2 == 0 ? amplitude : -amplitude;
    }
}

float Peak(const float* samples) noexcept {
    float peak = 0.0f;
    for (uint32 frame = 0; frame < Block; ++frame) {
        peak = math::Abs(samples[frame]) > peak ? math::Abs(samples[frame]) : peak;
    }

    return peak;
}

} // namespace

// 큰 신호(0 dBFS 가까이)는 줄고 Gain Envelope은 1보다 작으며 출력 = 지연 입력 × 이득이다.
TEST(SoundGraph_CompressorReducesLoudSignal) {
    NodeHarness node("Sound.Compressor", CompressorSettings(0), 0, 0, true);
    node.SetFloat(RatioPin, 4.0f);
    node.SetFloat(ThresholdPin, -20.0f);
    for (uint32 block = 0; block < SettleBlocks; ++block) {
        FillSquare(node, AudioPin, 0.9f);
        node.Run();
    }

    CHECK(Peak(node.AudioOut(0)) < 0.5f);
    const float gain = node.AudioOut(1)[Block - 1];
    CHECK(gain < 0.5f);
    CHECK(math::Abs(math::Abs(node.AudioOut(0)[Block - 1]) - 0.9f * gain) < 1.0e-3f);
}

// wet(mix 1)·dry(mix 0)·반반 모두 impulse가 frame 480 하나에만 나온다(어긋나면 둘로 갈린다).
TEST(SoundGraph_CompressorWetDryAligned) {
    const float mixes[] = {1.0f, 0.0f, 0.5f};
    for (const float mix : mixes) {
        NodeHarness node("Sound.Compressor", CompressorSettings(0), 0, 0, true);
        node.SetFloat(MixPin, mix);
        float output[2 * Block];
        RunImpulse(node, AudioPin, 0.01f, output, nullptr);
        for (uint32 frame = 0; frame < 2 * Block; ++frame) {
            CHECK(math::Abs(output[frame] - (frame == LookaheadFrames ? 0.01f : 0.0f)) < 1.0e-6f);
        }
    }
}

// Bypass도 lookahead만큼 늦고 Gain Envelope은 1이다.
TEST(SoundGraph_CompressorBypassKeepsLatency) {
    NodeHarness node("Sound.Compressor", CompressorSettings(0), 0, 0, true);
    node.SetBool(BypassPin, true);
    float output[2 * Block];
    float envelope[2 * Block];
    RunImpulse(node, AudioPin, 1.0f, output, envelope);
    for (uint32 frame = 0; frame < 2 * Block; ++frame) {
        CHECK(output[frame] == (frame == LookaheadFrames ? 1.0f : 0.0f));
        CHECK(envelope[frame] == 1.0f);
    }
}

// Analog Mode는 처리기 시간 상수를 바꿔 같은 입력의 이득이 달라진다(UE는 핀을 무시한다).
TEST(SoundGraph_CompressorAnalogModeApplies) {
    NodeHarness analog("Sound.Compressor", CompressorSettings(0), 0, 0, true);
    NodeHarness digital("Sound.Compressor", CompressorSettings(0), 0, 0, true);
    digital.SetBool(AnalogPin, false);
    const double attack = 0.005;
    analog.SetTime(AttackPin, attack);
    digital.SetTime(AttackPin, attack);
    FillSquare(analog, AudioPin, 0.9f);
    FillSquare(digital, AudioPin, 0.9f);
    analog.Run();
    digital.Run();
    // digital 시간 상수가 커서(4.6 대 1.0) 같은 attack에서 더 빨리 줄인다.
    CHECK(digital.AudioOut(1)[Block - 1] < analog.AudioOut(1)[Block - 1] - 1.0e-3f);
}

// 사이드체인: 조용한 본 신호도 큰 key에 눌리고, key가 조용하면 이득 1이다.
TEST(SoundGraph_CompressorSidechain) {
    constexpr uint32 SidechainPin = 8;
    NodeHarness keyed("Sound.Compressor", CompressorSettings(1), 0, 0, true);
    NodeHarness quiet("Sound.Compressor", CompressorSettings(1), 0, 0, true);
    for (uint32 block = 0; block < SettleBlocks; ++block) {
        FillSquare(keyed, AudioPin, 0.01f);
        FillSquare(keyed, SidechainPin, 0.9f);
        FillSquare(quiet, AudioPin, 0.01f);
        FillSquare(quiet, SidechainPin, 0.0f);
        keyed.Run();
        quiet.Run();
    }

    CHECK(keyed.AudioOut(1)[Block - 1] < 0.9f);
    CHECK(quiet.AudioOut(1)[Block - 1] == 1.0f);
    CHECK(Peak(keyed.AudioOut(0)) < Peak(quiet.AudioOut(0)));
}

// Limiter: +12 dB 올린 −6 dBFS 신호(봉우리 2)를 0 dB 문턱 아래로 누른다(attack 0·lookahead).
TEST(SoundGraph_LimiterHoldsThreshold) {
    NodeHarness node("Sound.Limiter", SoundNodeSettings{}, 0, 0, true);
    node.SetFloat(1, 12.0f);
    for (uint32 block = 0; block < SettleBlocks; ++block) {
        FillSquare(node, 0, 0.5f);
        node.Run();
    }

    const float peak = Peak(node.AudioOut(0));
    CHECK(peak <= 1.0f + 1.0e-4f);
    CHECK(peak > 0.9f);
}

// Limiter는 처리기 기본 10 ms만큼 늘 늦고(UE와 같다), Input Gain은 ±96 dB로 자른다(UE는 100까지).
TEST(SoundGraph_LimiterLatencyAndGainClamp) {
    NodeHarness node("Sound.Limiter", SoundNodeSettings{}, 0, 0, true);
    node.SetFloat(1, 200.0f);
    float output[2 * Block];
    RunImpulse(node, 0, 1.0e-6f, output, nullptr);
    const float expected =
        1.0e-6f * static_cast<float>(platform::PlatformMath::Pow(10.0, 96.0 / 20.0));
    for (uint32 frame = 0; frame < 2 * Block; ++frame) {
        CHECK(math::Abs(output[frame] - (frame == LookaheadFrames ? expected : 0.0f)) <
              expected * 1.0e-3f);
    }
}

} // namespace sound_graph_dynamics_node_tests_file
