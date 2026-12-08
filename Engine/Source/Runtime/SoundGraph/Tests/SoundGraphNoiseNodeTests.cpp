#include "SoundNodeHarness.h"

#include <Audio/Noise.h>
#include <Core/Math/PerlinNoise.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f6a2 잡음·Envelope Follower 시험이다(Docs/Design/AudioSystem 3.57.37절): White 범위·seed
// 재현·노드 stream, Pink는 white보다 작다, LF Noise 범위·Step Limit·보간·대응, Perlin 격자 0·음수
// X·시각 변형, Envelope Follower Peak·RMS·끔.
namespace sound_graph_noise_node_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr int32 FixedSeed = 11;
constexpr uint32 SettleBlocks = 200;
constexpr float Level = 0.5f;

double Rms(const float* samples) noexcept {
    double sum = 0.0;
    for (uint32 frame = 0; frame < Block; ++frame) {
        sum += static_cast<double>(samples[frame]) * samples[frame];
    }

    return math::Sqrt(sum / Block);
}

} // namespace

// White: [−1, 1), 같은 seed는 같은 값, seed −1은 노드마다 다르다. Pink는 white보다 훨씬 작다(UE).
TEST(SoundGraph_NoiseNode) {
    NodeHarness white("Sound.Noise", Ints(1), 0, 0);
    NodeHarness again("Sound.Noise", Ints(1), 0, 0);
    NodeHarness other("Sound.Noise", Ints(1), 0, 1);
    white.SetInt(0, FixedSeed);
    again.SetInt(0, FixedSeed);
    white.Run();
    again.Run();
    other.Run();
    bool inRange = true;
    bool same = true;
    for (uint32 frame = 0; frame < Block; ++frame) {
        inRange = inRange && white.AudioOut(0)[frame] >= -1.0f && white.AudioOut(0)[frame] < 1.0f;
        same = same && white.AudioOut(0)[frame] == again.AudioOut(0)[frame];
    }

    CHECK(inRange);
    CHECK(same);
    CHECK(other.AudioOut(0)[0] != white.AudioOut(0)[0]);

    NodeHarness pink("Sound.Noise", Ints(0));
    double pinkRms = 0.0;
    for (uint32 block = 0; block < 8; ++block) {
        pink.Run();
        pinkRms = Rms(pink.AudioOut(0));
    }

    CHECK(pinkRms > 0.0 && pinkRms < Rms(white.AudioOut(0)) * 0.3);
}

// LF Noise: Normalized ∈ [0, 1], Step Limit 0은 값이 바뀌지 않는다, Out은 Min·Max 대응이다.
TEST(SoundGraph_LfNoiseNode) {
    NodeHarness noise("Sound.LfNoise", SoundNodeSettings{});
    noise.SetFloat(0, 40.0f);
    noise.SetFloat(7, 10.0f);
    noise.SetFloat(8, 20.0f);
    bool inRange = true;
    for (uint32 block = 0; block < SettleBlocks; ++block) {
        noise.Run();
        inRange = inRange && noise.FloatOut(1) >= 0.0f && noise.FloatOut(1) <= 1.0f &&
                  noise.FloatOut(0) >= 10.0f && noise.FloatOut(0) <= 20.0f;
    }

    CHECK(inRange);

    NodeHarness flat("Sound.LfNoise", SoundNodeSettings{});
    flat.SetFloat(0, 40.0f);
    flat.SetFloat(6, 0.0f);
    flat.Run();
    const float first = flat.FloatOut(1);
    bool constant = true;
    for (uint32 block = 0; block < SettleBlocks; ++block) {
        flat.Run();
        constant = constant && math::Abs(flat.FloatOut(1) - first) < 1.0e-6f;
    }

    CHECK(constant);
}

// Perlin: 정수 격자에서 0, 음수 X도 값이 있다(UE Float는 0 — 고침), 시각 변형은 흐른다.
TEST(SoundGraph_PerlinNoiseNode) {
    CHECK(math::PerlinNoise1D(3.0f) == 0.0f);
    CHECK(math::PerlinNoise1D(-2.5f) != 0.0f);
    NodeHarness perlin("Sound.PerlinNoise", Ints(0, 0));
    perlin.SetFloat(2, 0.0f);
    perlin.SetFloat(0, 7.0f);
    perlin.Run();
    CHECK(perlin.FloatOut(1) == 0.0f);
    CHECK(perlin.FloatOut(0) == 0.0f);
    perlin.SetFloat(0, -7.5f);
    perlin.Run();
    CHECK(perlin.FloatOut(1) != 0.0f);

    NodeHarness clock("Sound.PerlinNoise", Ints(1, 1));
    clock.SetFloat(1, 0.0f);
    clock.Run();
    CHECK(clock.AudioOut(1)[0] == 0.0f);
    CHECK(clock.AudioOut(1)[Block - 1] != 0.0f);
}

// Envelope Follower: Attack 0이면 Peak는 바로 |x|, RMS는 상수 입력의 크기로 모이고, 끄면 0이다.
TEST(SoundGraph_EnvelopeFollowerNode) {
    NodeHarness peak("Sound.EnvelopeFollower", SoundNodeSettings{});
    peak.SetTime(2, 0.0);
    for (uint32 frame = 0; frame < Block; ++frame) {
        peak.AudioIn(1)[frame] = frame % 2 == 0 ? Level : -Level;
    }

    peak.Run();
    CHECK(peak.AudioOut(1)[3] == Level);
    CHECK(peak.FloatOut(0) == Level);

    NodeHarness rms("Sound.EnvelopeFollower", SoundNodeSettings{});
    rms.SetInt(4, 2);
    for (uint32 frame = 0; frame < Block; ++frame) {
        rms.AudioIn(1)[frame] = Level;
    }

    for (uint32 block = 0; block < SettleBlocks; ++block) {
        rms.Run();
    }

    CHECK(math::Abs(rms.FloatOut(0) - Level) < 1.0e-3f);
    rms.SetBool(0, false);
    rms.Run();
    CHECK(rms.FloatOut(0) == 0.0f && rms.AudioOut(1)[0] == 0.0f);
}

} // namespace sound_graph_noise_node_tests_file
