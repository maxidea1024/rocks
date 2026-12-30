#include "SoundNodeHarness.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// AU10f6b2 Dynamic Filter·Band Splitter 시험이다(Docs/Design/AudioSystem 3.57.39절): 문턱 아래는
// 그대로 통과, 기본 주파수에서도 큰 신호를 줄인다(UE 기본 G 결함 고침 — High Shelf G·√A0 포함),
// Gain 핀은 중심을 올린다, 사이드체인 키, Band Splitter는 띠 합이 전대역(LR4·LR2 뒤집기·차수
// 넷 보정)이고 띠가 갈린다.
namespace sound_graph_dynamic_filter_tests_file {

using namespace sound_node_harness;

namespace {

constexpr uint32 Block = SoundGraphBlockFrames;
constexpr uint32 SettleBlocks = 80;
// RMS는 마지막 블록 여럿으로 잰다(사인이 블록 길이로 정수 주기가 아니어도 흔들리지 않게).
constexpr uint32 MeasureBlocks = 40;
constexpr double Rate = static_cast<double>(audio::DefaultMixSampleRate);
constexpr double TwoPi = 2.0 * 3.14159265358979323846;
constexpr float Loud = 1.0f;
constexpr float Quiet = 1.0e-3f;

void FillSine(float* samples, uint32 block, double frequency, float amplitude) noexcept {
    for (uint32 frame = 0; frame < Block; ++frame) {
        samples[frame] =
            amplitude *
            static_cast<float>(math::Sin(TwoPi * frequency * (block * Block + frame) / Rate));
    }
}

double SquareSum(const float* samples) noexcept {
    double sum = 0.0;
    for (uint32 frame = 0; frame < Block; ++frame) {
        sum += static_cast<double>(samples[frame]) * samples[frame];
    }

    return sum;
}

double MeasuredRms(double sum) noexcept {
    return math::Sqrt(sum / (static_cast<double>(MeasureBlocks) * Block));
}

bool Measuring(uint32 block) noexcept {
    return block + MeasureBlocks >= SettleBlocks;
}

// pin에 frequency 사인을 넣고 마지막 블록들의 입력·출력 RMS를 돌려준다.
struct RunResult {
    double input = 0.0;
    double output = 0.0;
};

RunResult RunDynamic(NodeHarness& node, double frequency, float amplitude, float key = -1.0f,
                     uint32 keyPin = 1) noexcept {
    RunResult result;
    for (uint32 block = 0; block < SettleBlocks; ++block) {
        FillSine(node.AudioIn(0), block, frequency, amplitude);
        if (key >= 0.0f) {
            FillSine(node.AudioIn(keyPin), block, frequency, key);
        }

        node.Run();
        if (Measuring(block)) {
            result.input += SquareSum(node.AudioIn(0));
            result.output += SquareSum(node.AudioOut(0));
        }
    }

    result.input = MeasuredRms(result.input);
    result.output = MeasuredRms(result.output);
    return result;
}

} // namespace

// 문턱(−12 dB) 훨씬 아래는 이득 1이라 출력 = 입력이다.
TEST(SoundGraph_DynamicFilterQuietPasses) {
    NodeHarness filter("Sound.DynamicFilter", SoundNodeSettings{});
    const RunResult result = RunDynamic(filter, 1000.0, Quiet);
    for (uint32 frame = 0; frame < Block; ++frame) {
        CHECK(math::Abs(filter.AudioOut(0)[frame] - filter.AudioIn(0)[frame]) < 1.0e-6f);
    }

    CHECK(result.output > 0.0);
}

// 기본 주파수(1 kHz) 그대로도 큰 신호를 줄인다(UE는 G를 계산하지 않아 통과 — 고침). 세 형식 모두.
TEST(SoundGraph_DynamicFilterCompressesAtDefaultFrequency) {
    for (int32 type = 0; type < 3; ++type) {
        NodeHarness filter("Sound.DynamicFilter", SoundNodeSettings{});
        filter.SetInt(1, type);
        const RunResult result = RunDynamic(filter, 1000.0, Loud);
        CHECK(result.output < result.input * 0.9);
    }
}

// Gain 핀은 문턱 아래에서도 중심 주파수를 올린다(Bell +12 dB → 약 4배).
TEST(SoundGraph_DynamicFilterGainBoosts) {
    NodeHarness filter("Sound.DynamicFilter", SoundNodeSettings{});
    filter.SetFloat(8, 12.0f);
    const RunResult result = RunDynamic(filter, 1000.0, Quiet);
    CHECK(result.output > result.input * 3.0);
    CHECK(result.output < result.input * 5.0);
}

// 사이드체인 변형은 Sidechain 입력으로 감지한다: 조용한 본 신호도 큰 키에 눌리고(Bell 중심 약
// −4.5 dB), 키가 없으면 통과한다.
TEST(SoundGraph_DynamicFilterSidechain) {
    SoundNodeSettings settings{};
    settings.ints[0] = 1;
    NodeHarness keyed("Sound.DynamicFilter", settings);
    const RunResult pressed = RunDynamic(keyed, 1000.0, Quiet, Loud);
    CHECK(pressed.output < pressed.input * 0.8);

    NodeHarness silent("Sound.DynamicFilter", settings);
    const RunResult open = RunDynamic(silent, 1000.0, Quiet, 0.0f);
    CHECK(math::Abs(open.output - open.input) < open.input * 1.0e-3);
}

// 잘못된 변형 설정은 describe가 거부한다.
TEST(SoundGraph_DynamicFilterRejectsBadSettings) {
    SoundNodeSettings settings{};
    settings.ints[0] = 2;
    SoundNodeLayout layout;
    CHECK(!FindSoundNodeType("Sound.DynamicFilter")->describe(settings, layout));

    SoundNodeSettings splitter{};
    splitter.ints[0] = 6;
    splitter.ints[1] = 1;
    SoundNodeLayout splitterLayout;
    CHECK(!FindSoundNodeType("Sound.BandSplitter")->describe(splitter, splitterLayout));
}

namespace {

SoundNodeSettings SplitterSettings(int32 bands, int32 channels) noexcept {
    SoundNodeSettings settings{};
    settings.ints[0] = bands;
    settings.ints[1] = channels;
    return settings;
}

// frequency 사인을 넣고 마지막 블록들의 띠별 RMS와 띠 합 RMS를 잰다.
struct SplitResult {
    double input = 0.0;
    double sum = 0.0;
    double bands[5] = {};
};

SplitResult RunSplitter(NodeHarness& node, uint32 bands, uint32 channels,
                        double frequency) noexcept {
    SplitResult result;
    float sum[Block];
    for (uint32 block = 0; block < SettleBlocks; ++block) {
        for (uint32 channel = 0; channel < channels; ++channel) {
            FillSine(node.AudioIn(channel), block, frequency, Loud);
        }

        node.Run();
        for (uint32 frame = 0; frame < Block; ++frame) {
            sum[frame] = 0.0f;
        }

        for (uint32 band = 0; band < bands; ++band) {
            const float* out = node.AudioOut(band * channels);
            if (Measuring(block)) {
                result.bands[band] += SquareSum(out);
            }

            for (uint32 frame = 0; frame < Block; ++frame) {
                sum[frame] += out[frame];
            }
        }

        if (Measuring(block)) {
            result.input += SquareSum(node.AudioIn(0));
            result.sum += SquareSum(sum);
        }
    }

    for (uint32 band = 0; band < bands; ++band) {
        result.bands[band] = MeasuredRms(result.bands[band]);
    }

    result.input = MeasuredRms(result.input);
    result.sum = MeasuredRms(result.sum);
    return result;
}

} // namespace

// LR4(기본 차수) 두 띠: 띠 합은 크기가 평평(allpass)하고, 저역은 band 0·고역은 band 1에 간다.
TEST(SoundGraph_BandSplitterTwoBands) {
    const double frequencies[] = {100.0, 500.0, 5000.0};
    for (const double frequency : frequencies) {
        NodeHarness splitter("Sound.BandSplitter", SplitterSettings(2, 1));
        const SplitResult result = RunSplitter(splitter, 2, 1, frequency);
        CHECK(math::Abs(result.sum - result.input) < result.input * 0.02);
        if (frequency < 200.0) {
            CHECK(result.bands[1] < result.bands[0] * 0.05);
        } else if (frequency > 2000.0) {
            CHECK(result.bands[0] < result.bands[1] * 0.05);
        }
    }
}

// Two Pole(단 하나 — 홀수)은 홀수 띠를 뒤집어 합이 평평하다.
TEST(SoundGraph_BandSplitterOddOrderInverts) {
    NodeHarness splitter("Sound.BandSplitter", SplitterSettings(2, 1));
    splitter.SetInt(1, 0);
    const SplitResult result = RunSplitter(splitter, 2, 1, 500.0);
    CHECK(math::Abs(result.sum - result.input) < result.input * 0.02);
}

// 스테레오 네 띠·보정 켬: 띠 합이 평평하고 출력 순서는 띠마다 L·R이다.
TEST(SoundGraph_BandSplitterStereoCompensated) {
    const double frequencies[] = {300.0, 800.0, 1800.0};
    for (const double frequency : frequencies) {
        NodeHarness splitter("Sound.BandSplitter", SplitterSettings(4, 2));
        const SplitResult result = RunSplitter(splitter, 4, 2, frequency);
        CHECK(math::Abs(result.sum - result.input) < result.input * 0.03);
        for (uint32 band = 0; band < 4; ++band) {
            const float* left = splitter.AudioOut(band * 2);
            const float* right = splitter.AudioOut(band * 2 + 1);
            for (uint32 frame = 0; frame < Block; ++frame) {
                CHECK(left[frame] == right[frame]);
            }
        }
    }
}

// 다섯 띠·차수 넷 모두 보정하면 띠 합이 평평하다(보정은 LP + HP 병렬 — UE AllPass biquad는 Q가
// 맞지 않아 네 띠 800 Hz에서 −3 dB였다. 단 Q는 LR — UE 같은 Q는 Eight Pole에서 +2.6 dB였다).
TEST(SoundGraph_BandSplitterCompensatedAllOrders) {
    const double frequencies[] = {300.0, 800.0, 1800.0};
    for (int32 order = 0; order < 4; ++order) {
        for (const double frequency : frequencies) {
            NodeHarness splitter("Sound.BandSplitter", SplitterSettings(5, 1));
            splitter.SetInt(1, order);
            const SplitResult result = RunSplitter(splitter, 5, 1, frequency);
            CHECK(math::Abs(result.sum - result.input) < result.input * 0.005);
        }
    }
}

// 보정을 끄면 band 0은 LP만 거친다(UE는 allpass를 남긴다 — 고침): 저역 사인의 band 0은 보정 켠
// 결과와 위상이 다르고 크기는 같다.
TEST(SoundGraph_BandSplitterUncompensatedLowBand) {
    NodeHarness on("Sound.BandSplitter", SplitterSettings(3, 1));
    NodeHarness off("Sound.BandSplitter", SplitterSettings(3, 1));
    off.SetBool(2, false);
    const SplitResult compensated = RunSplitter(on, 3, 1, 100.0);
    const SplitResult plain = RunSplitter(off, 3, 1, 100.0);
    CHECK(math::Abs(plain.bands[0] - compensated.bands[0]) < compensated.bands[0] * 0.02);
    double difference = 0.0;
    for (uint32 frame = 0; frame < Block; ++frame) {
        difference += math::Abs(on.AudioOut(0)[frame] - off.AudioOut(0)[frame]);
    }

    CHECK(difference > 1.0e-3);
}

} // namespace sound_graph_dynamic_filter_tests_file
