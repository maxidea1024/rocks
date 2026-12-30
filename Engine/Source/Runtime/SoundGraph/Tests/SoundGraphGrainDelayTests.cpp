#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>

// AU10f6c2 Grain Delay 시험이다(Docs/Design/AudioSystem 3.57.40절): 음높이 그대로면 탭이 지연 +
// L/2에 서고 trigger frame은 한 번만 처리한다(UE 두 번 — 고침), envelope 여섯, +12 반음은 한
// 옥타브(UE는 두 번 곱해 두 옥타브 — 고침), 무작위는 grain마다(UE 블록마다 — 고침), grain 상한,
// 되먹임과 상한 0.95, limiter 자원은 겹친 grain 합을 −6 dB 근처로 누른다.
namespace sound_graph_grain_delay_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr double Rate = static_cast<double>(audio::DefaultMixSampleRate);
constexpr double EnvelopeLast = 1023.0;

constexpr uint32 SpawnPin = 1;
constexpr uint32 DelayPin = 2;
constexpr uint32 DelayRangePin = 3;
constexpr uint32 DurationPin = 4;
constexpr uint32 PitchPin = 6;
constexpr uint32 EnvelopePin = 8;
constexpr uint32 CountPin = 9;
constexpr uint32 FeedbackPin = 10;

// 20 ms grain은 960 frame·창 20 ms → 탭 지연 + 10 ms(480 frame)다.
constexpr float ShortGrainMs = 20.0f;
constexpr uint32 ShortTapFrames = 480;
constexpr uint32 ShortGrainFrames = 960;

double Triangle(double fraction) noexcept {
    const double half = 0.5 * EnvelopeLast;
    const double x = (fraction * EnvelopeLast - half) / half;
    return 1.0 - (x < 0.0 ? -x : x);
}

void SetupGrain(NodeHarness& node, float delayMs, float durationMs, int32 envelope) noexcept {
    node.SetFloat(DelayPin, delayMs);
    node.SetFloat(DurationPin, durationMs);
    node.SetInt(EnvelopePin, envelope);
}

// 블록 blocks개를 돌린다. 입력은 전체 frame impulse 하나, trigger는 첫 블록 frame들이다. 출력을
// output(blocks × Block)에 모은다.
void RunGrain(NodeHarness& node, uint32 blocks, uint32 impulseFrame, const uint32* spawns,
              uint32 spawnCount, float* output) noexcept {
    for (uint32 block = 0; block < blocks; ++block) {
        for (uint32 frame = 0; frame < Block; ++frame) {
            node.AudioIn(0)[frame] = block * Block + frame == impulseFrame ? 1.0f : 0.0f;
        }

        node.TriggerIn(SpawnPin).Clear();
        if (block == 0) {
            for (uint32 index = 0; index < spawnCount; ++index) {
                node.TriggerIn(SpawnPin).Add(spawns[index]);
            }
        }

        node.Run();
        for (uint32 frame = 0; frame < Block; ++frame) {
            output[block * Block + frame] = node.AudioOut(0)[frame];
        }
    }
}

// |값| > 문턱인 frame 무리(3 frame 넘게 떨어지면 새 무리) 수다.
uint32 CountClusters(const float* output, uint32 frames) noexcept {
    uint32 clusters = 0;
    int64 lastHit = -100;
    for (uint32 frame = 0; frame < frames; ++frame) {
        if (math::Abs(output[frame]) > 1.0e-3f) {
            if (static_cast<int64>(frame) - lastHit > 3) {
                ++clusters;
            }

            lastHit = frame;
        }
    }

    return clusters;
}

} // namespace

// 음높이 그대로: 탭은 지연 + L/2(UE 구조), frame 100에서 만든 grain에 impulse가 frame 480에 닿고
// 이득은 Triangle((480 − 100)/960)이다. trigger frame을 두 번 처리하면 한 frame 당겨진다.
TEST(SoundGraph_GrainDelayUnityTap) {
    constexpr uint32 Blocks = 5;
    NodeHarness node("Sound.GrainDelay", SoundNodeSettings{});
    SetupGrain(node, 0.0f, ShortGrainMs, 1);
    const uint32 spawns[] = {100};
    float output[Blocks * Block];
    RunGrain(node, Blocks, 0, spawns, 1, output);
    const auto expected =
        static_cast<float>(Triangle(static_cast<double>(ShortTapFrames - 100) / ShortGrainFrames));
    for (uint32 frame = 0; frame < Blocks * Block; ++frame) {
        CHECK(math::Abs(output[frame] - (frame == ShortTapFrames ? expected : 0.0f)) < 1.0e-4f);
    }
}

// envelope 여섯(UE 식): frame 240에서 만든 grain에 impulse가 frame 480(비율 0.25)에 닿는다.
TEST(SoundGraph_GrainDelayEnvelopes) {
    constexpr uint32 Blocks = 3;
    const double q = 0.25;
    const double gaussianX = (q * EnvelopeLast - 0.5 * EnvelopeLast) / (0.15 * EnvelopeLast);
    const double expected[] = {platform::PlatformMath::Exp(-0.5 * gaussianX * gaussianX),
                               Triangle(q),
                               1.0 - q,
                               q,
                               (1.0 - q) * (1.0 - q) * (1.0 - q) * (1.0 - q),
                               q * q * q * q};
    for (int32 envelope = 0; envelope < 6; ++envelope) {
        NodeHarness node("Sound.GrainDelay", SoundNodeSettings{});
        SetupGrain(node, 0.0f, ShortGrainMs, envelope);
        const uint32 spawns[] = {240};
        float output[Blocks * Block];
        RunGrain(node, Blocks, 0, spawns, 1, output);
        CHECK(math::Abs(output[ShortTapFrames] - static_cast<float>(expected[envelope])) < 2.0e-3f);
    }
}

// +12 반음은 한 옥타브: 375 Hz 사인이 750 Hz가 된다(100 ms에 영점 교차 약 150 — UE는 두 번 곱해
// 1500 Hz, 약 300).
TEST(SoundGraph_GrainDelayPitchOnce) {
    constexpr uint32 Blocks = 30;
    constexpr uint32 MeasureFrom = 2400;
    constexpr uint32 MeasureFrames = 4800;
    NodeHarness node("Sound.GrainDelay", SoundNodeSettings{});
    SetupGrain(node, 0.0f, 1000.0f, 0);
    node.SetFloat(PitchPin, 12.0f);
    float output[Blocks * Block];
    for (uint32 block = 0; block < Blocks; ++block) {
        for (uint32 frame = 0; frame < Block; ++frame) {
            node.AudioIn(0)[frame] = static_cast<float>(
                math::Sin(2.0 * 3.14159265358979 * 375.0 * (block * Block + frame) / Rate));
        }

        node.TriggerIn(SpawnPin).Clear();
        if (block == 0) {
            node.TriggerIn(SpawnPin).Add(0);
        }

        node.Run();
        for (uint32 frame = 0; frame < Block; ++frame) {
            output[block * Block + frame] = node.AudioOut(0)[frame];
        }
    }

    uint32 crossings = 0;
    for (uint32 frame = MeasureFrom + 1; frame < MeasureFrom + MeasureFrames; ++frame) {
        if ((output[frame - 1] < 0.0f) != (output[frame] < 0.0f)) {
            ++crossings;
        }
    }

    CHECK(crossings > 120);
    CHECK(crossings < 180);
}

// 무작위 지연은 grain마다 뽑는다: 같은 블록 두 grain의 impulse가 다른 frame에 닿는다. Max Grain
// Count 1이면 둘째는 버린다.
TEST(SoundGraph_GrainDelayRandomPerGrain) {
    // 200 ms grain(창 100 ms → 탭 지연 + 50 ms)이라 지연 10–70 ms의 impulse가 grain 안(60–120 ms)에
    // 닿는다.
    constexpr uint32 Blocks = 24;
    constexpr float LongGrainMs = 200.0f;
    const uint32 spawns[] = {0, 1};
    float output[Blocks * Block];
    NodeHarness node("Sound.GrainDelay", SoundNodeSettings{}, 7);
    SetupGrain(node, 40.0f, LongGrainMs, 1);
    node.SetFloat(DelayRangePin, 60.0f);
    RunGrain(node, Blocks, 0, spawns, 2, output);
    CHECK(CountClusters(output, Blocks * Block) == 2);

    NodeHarness single("Sound.GrainDelay", SoundNodeSettings{}, 7);
    SetupGrain(single, 40.0f, LongGrainMs, 1);
    single.SetFloat(DelayRangePin, 60.0f);
    single.SetInt(CountPin, 1);
    RunGrain(single, Blocks, 0, spawns, 2, output);
    CHECK(CountClusters(output, Blocks * Block) == 1);
}

// 되먹임: 출력이 다음 frame 입력에 더해져 한 탭 뒤 다시 나온다. 1은 0.95로 자른다.
TEST(SoundGraph_GrainDelayFeedback) {
    constexpr uint32 Blocks = 20;
    constexpr uint32 Tap = 2400;
    constexpr uint32 Duration = 48000;
    NodeHarness node("Sound.GrainDelay", SoundNodeSettings{});
    SetupGrain(node, 0.0f, 1000.0f, 1);
    node.SetFloat(FeedbackPin, 1.0f);
    const uint32 spawns[] = {0};
    float output[Blocks * Block];
    RunGrain(node, Blocks, 0, spawns, 1, output);
    const auto first = static_cast<float>(Triangle(static_cast<double>(Tap) / Duration));
    CHECK(math::Abs(output[Tap] - first) < 1.0e-4f);
    const auto echo =
        static_cast<float>(0.95 * first * Triangle(static_cast<double>(2 * Tap + 1) / Duration));
    CHECK(math::Abs(output[2 * Tap + 1] - echo) < 1.0e-4f);
}

// limiter(노드 자원): 10 ms마다 만든 grain(겹침 약 13개)의 합을 −6 dB(0.5) 근처로 누른다.
TEST(SoundGraph_GrainDelayLimiterResource) {
    SystemAllocator allocator;
    SoundGraphBuilder builder(allocator);
    const uint32 oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{}).Value();
    const uint32 repeat = builder.AddNode("Sound.TriggerRepeat", SoundNodeSettings{}).Value();
    const uint32 grain = builder.AddNode("Sound.GrainDelay", SoundNodeSettings{}).Value();
    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, repeat, 0).IsOk() &&
                    builder.SetDefault(repeat, 2, SoundValue::Time(0.01)).IsOk() &&
                    builder.Connect(repeat, 0, grain, SpawnPin).IsOk() &&
                    builder.Connect(oscillator, 0, grain, 0).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, grain, 0).IsOk();
    REQUIRE(ok);
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    REQUIRE(built);
    auto instance = SoundGraphInstance::TryCreate(built.Value(), SoundNodeEnvironment{}, allocator);
    REQUIRE(instance);
    float peak = 0.0f;
    for (uint32 block = 0; block < 120; ++block) {
        instance.Value()->RenderBlock();
        if (block >= 60) {
            const float* out = instance.Value()->Output(0);
            for (uint32 frame = 0; frame < Block; ++frame) {
                peak = math::Abs(out[frame]) > peak ? math::Abs(out[frame]) : peak;
            }
        }
    }

    CHECK(peak > 0.3f);
    CHECK(peak < 0.6f);
}

} // namespace sound_graph_grain_delay_tests_file
