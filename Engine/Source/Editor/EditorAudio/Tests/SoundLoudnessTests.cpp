#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Analyzers/SoundLoudness.h"

#include <Audio/Decibels.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// Loudness의 시험이다(Docs/Design/AudioSystem 3.60c.6절): EBU Tech 3341·3342의 기준 신호, 채널
// 무게, 표본율, 재기의 시작·끝·다시 시작, 표본 사이 최대.
namespace sound_loudness_tests_file {

using namespace rocks;

namespace {

constexpr uint32 Rate = 48000;
constexpr uint32 Block = 480;
constexpr uint32 MaxChannels = 8;
constexpr float ToneHertz = 1000.0f;

// 채널마다 진폭이 decibels(-200 밑이면 무음)인 1 kHz 사인파를 seconds 동안 넣는다.
void FeedTone(editor::SoundLoudness& loudness, uint32 rate, Span<const float> decibels,
              float seconds) noexcept {
    static float samples[MaxChannels][Block];
    const float* channels[MaxChannels] = {};
    for (uint32 channel = 0; channel < decibels.Size(); ++channel) {
        channels[channel] = samples[channel];
    }

    const uint64 frames = static_cast<uint64>(static_cast<double>(seconds) * rate);
    for (uint64 begin = 0; begin < frames; begin += Block) {
        for (uint32 frame = 0; frame < Block; ++frame) {
            const double turns =
                static_cast<double>((begin + frame) % rate) * static_cast<double>(ToneHertz) / rate;
            const float wave = static_cast<float>(math::Sin(math::TwoPi<double> * turns));
            for (uint32 channel = 0; channel < decibels.Size(); ++channel) {
                samples[channel][frame] = decibels[channel] < -200.0f
                                              ? 0.0f
                                              : wave * audio::DecibelsToLinear(decibels[channel]);
            }
        }

        loudness.Process(channels, Block);
    }
}

void FeedStereo(editor::SoundLoudness& loudness, float decibels, float seconds) noexcept {
    const float levels[] = {decibels, decibels};
    FeedTone(loudness, Rate, levels, seconds);
}

bool Near(const Optional<float>& value, float expected, float tolerance) noexcept {
    return value && math::Abs(*value - expected) <= tolerance;
}

} // namespace

TEST(EditorAudio_SoundLoudnessStereoTone) {
    SystemAllocator allocator;
    editor::SoundLoudness loudness(allocator);
    CHECK(!loudness.Reset(3, Rate) && !loudness.Reset(2, 0));
    // 표본율이 달라도 같은 값이다(EBU Tech 3341 시험 1).
    for (const uint32 rate : {Rate, 44100u, 96000u}) {
        REQUIRE(loudness.Reset(2, rate));
        loudness.Begin();
        const float levels[] = {-23.0f, -23.0f};
        FeedTone(loudness, rate, levels, 0.35f);
        CHECK(!loudness.Values().momentary && !loudness.Values().integrated);
        FeedTone(loudness, rate, levels, 4.65f);
        const editor::SoundLoudnessValues& values = loudness.Values();
        CHECK(Near(values.momentary, -23.0f, 0.1f) && Near(values.shortTerm, -23.0f, 0.1f));
        CHECK(Near(values.integrated, -23.0f, 0.1f) && Near(values.range, 0.0f, 0.1f));
        CHECK(Near(values.truePeak, -23.0f, 0.2f));
        CHECK(math::Abs(values.measuredSeconds - 5.0f) < 0.15f);
    }
}

TEST(EditorAudio_SoundLoudnessChannelWeights) {
    SystemAllocator allocator;
    editor::SoundLoudness loudness(allocator);
    constexpr float Silent = -300.0f;
    // 채널 하나는 둘보다 3 dB 작다.
    REQUIRE(loudness.Reset(1, Rate));
    const float mono[] = {-20.0f};
    FeedTone(loudness, Rate, mono, 0.6f);
    CHECK(Near(loudness.Values().momentary, -23.0f, 0.1f));
    // 재기 전에도 momentary는 나오고 integrated는 없다.
    CHECK(!loudness.Values().integrated && loudness.Values().measuredSeconds == 0.0f);

    // 5.1의 LFE는 세지 않고, 옆 채널은 1.5 dB 크다(EBU Tech 3341 시험 6).
    REQUIRE(loudness.Reset(6, Rate));
    const float surround[] = {-28.0f, -28.0f, -24.0f, -10.0f, -30.0f, -30.0f};
    FeedTone(loudness, Rate, surround, 0.6f);
    CHECK(Near(loudness.Values().momentary, -23.0f, 0.1f));

    // 7.1의 뒤 채널은 앞과 같다.
    REQUIRE(loudness.Reset(8, Rate));
    const float back[] = {Silent, Silent, Silent, Silent, Silent, Silent, -20.0f, Silent};
    FeedTone(loudness, Rate, back, 0.6f);
    CHECK(Near(loudness.Values().momentary, -23.0f, 0.1f));
}

TEST(EditorAudio_SoundLoudnessGate) {
    SystemAllocator allocator;
    editor::SoundLoudness loudness(allocator);
    REQUIRE(loudness.Reset(2, Rate));
    loudness.Begin();
    // 조용한 구간은 전체 크기에 들지 않는다(EBU Tech 3341 시험 4의 짧은 꼴).
    FeedStereo(loudness, -72.0f, 5.0f);
    CHECK(!loudness.Values().integrated && !loudness.Values().range);
    CHECK(Near(loudness.Values().momentary, editor::MinLoudness, 0.0f));
    FeedStereo(loudness, -36.0f, 5.0f);
    CHECK(Near(loudness.Values().integrated, -36.0f, 0.2f));
    FeedStereo(loudness, -23.0f, 30.0f);
    FeedStereo(loudness, -36.0f, 5.0f);
    FeedStereo(loudness, -72.0f, 5.0f);
    CHECK(Near(loudness.Values().integrated, -23.0f, 0.1f));
}

TEST(EditorAudio_SoundLoudnessRange) {
    SystemAllocator allocator;
    editor::SoundLoudness loudness(allocator);
    REQUIRE(loudness.Reset(2, Rate));
    loudness.Begin();
    // EBU Tech 3342 시험 1이다.
    FeedStereo(loudness, -20.0f, 20.0f);
    FeedStereo(loudness, -30.0f, 20.0f);
    CHECK(Near(loudness.Values().range, 10.0f, 1.0f));
}

TEST(EditorAudio_SoundLoudnessBeginAndFinish) {
    SystemAllocator allocator;
    editor::SoundLoudness loudness(allocator);
    REQUIRE(loudness.Reset(2, Rate));
    loudness.Begin();
    FeedStereo(loudness, -20.0f, 2.0f);
    CHECK(Near(loudness.Values().integrated, -20.0f, 0.1f));

    // 다시 시작하면 앞 소리는 잊는다.
    const uint64 revision = loudness.Revision();
    loudness.Restart();
    CHECK(loudness.Revision() != revision && !loudness.Values().integrated &&
          !loudness.Values().truePeak && loudness.Values().measuredSeconds == 0.0f);
    FeedStereo(loudness, -40.0f, 2.0f);
    CHECK(Near(loudness.Values().integrated, -40.0f, 0.1f));
    CHECK(Near(loudness.Values().truePeak, -40.0f, 0.3f));

    // 그만 재면 전체 값은 남고 momentary만 따라간다.
    loudness.Finish();
    const float seconds = loudness.Values().measuredSeconds;
    FeedStereo(loudness, -10.0f, 1.0f);
    CHECK(Near(loudness.Values().integrated, -40.0f, 0.1f));
    CHECK(Near(loudness.Values().truePeak, -40.0f, 0.3f));
    CHECK(Near(loudness.Values().momentary, -10.0f, 0.1f));
    CHECK(loudness.Values().measuredSeconds == seconds);
    loudness.Clear();
    CHECK(!loudness.Values().momentary && !loudness.Values().integrated);
}

TEST(EditorAudio_SoundTruePeakFindsPeaksBetweenSamples) {
    // 표본율의 4분의 1이고 45도 어긋난 사인파는 표본이 봉우리의 0.707배에만 놓인다.
    editor::SoundTruePeak peak;
    float samples[Block];
    for (uint32 frame = 0; frame < Block; ++frame) {
        const float turns = static_cast<float>(frame % 4) * 0.25f + 0.125f;
        samples[frame] = 0.5f * math::Sin(math::TwoPi<float> * turns);
        CHECK(math::Abs(samples[frame]) < 0.36f);
    }

    peak.Process(samples, Block);
    CHECK(math::Abs(peak.Peak() - 0.5f) < 0.02f);

    // 표본 자리의 봉우리는 그대로다. 사이 값이 봉우리를 지나도록 앞뒤에 무음을 둔다.
    editor::SoundTruePeak still;
    float pulse[64] = {};
    pulse[32] = 1.0f;
    still.Process(pulse, 64);
    CHECK(still.Peak() == 1.0f);

    // 다시 재면 앞 소리가 섞이지 않는다.
    float silence[32] = {};
    peak.ClearPeak();
    peak.Process(silence, 32);
    CHECK(peak.Peak() == 0.0f);
}

} // namespace sound_loudness_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
