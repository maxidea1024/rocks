#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Analyzers/SoundAnalyzers.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 분석기 계산의 시험이다(Docs/Design/AudioSystem 3.60c.6절): Meter의 채널마다의 값과 머무는 최대,
// Oscilloscope의 창과 trigger 자리, Spectrum의 봉우리 자리와 크기, Spectrogram의 이력,
// Vectorscope의 창, 끝난 뒤의 Loudness, 유한하지 않은 표본.
namespace sound_analyzer_tests_file {

using namespace rocks;
using editor::SoundScopeTrigger;

namespace {

constexpr uint32 Rate = 48000;
constexpr uint32 Block = 512;

// 채널마다 진폭과 주파수가 다른 사인파다. 이어서 만들면 위상이 이어진다.
struct Tone {
    float amplitude = 0.0f;
    float hertz = 0.0f;
};

struct ToneSource {
    ToneSource(Tone left, Tone right) noexcept : tones{left, right} {
        targets[0] = samples[0];
        targets[1] = samples[1];
    }

    float* const* Next() noexcept {
        for (uint32 channel = 0; channel < 2; ++channel) {
            for (uint32 frame = 0; frame < Block; ++frame) {
                const double turns = static_cast<double>(at + frame) *
                                     static_cast<double>(tones[channel].hertz) / Rate;
                samples[channel][frame] =
                    tones[channel].amplitude *
                    static_cast<float>(math::Sin(math::TwoPi<double> * turns));
            }
        }

        at += Block;
        return targets;
    }

    Tone tones[2];
    uint64 at = 0;
    float samples[2][Block] = {};
    float* targets[2] = {};
};

template <class Analyzer>
void Feed(Analyzer& analyzer, ToneSource& source, float seconds) noexcept {
    const uint32 blocks = static_cast<uint32>(seconds * static_cast<float>(Rate) / Block) + 1;
    for (uint32 block = 0; block < blocks; ++block) {
        analyzer.Process(source.Next(), Block);
    }
}

bool Near(float value, float expected, float tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

uint32 LoudestBand(const editor::SoundSpectrum& spectrum) noexcept {
    uint32 best = 0;
    for (uint32 band = 1; band < spectrum.Bands().Size(); ++band) {
        best = spectrum.Bands()[band] > spectrum.Bands()[best] ? band : best;
    }

    return best;
}

} // namespace

TEST(EditorAudio_SoundMeterLevels) {
    SystemAllocator allocator;
    editor::SoundMeter meter(allocator);
    CHECK(meter.Levels().IsEmpty());
    REQUIRE(meter.Reset(2, Rate));
    REQUIRE(meter.Levels().Size() == 2);
    ToneSource tone({0.5f, 1000.0f}, {0.25f, 1000.0f});
    Feed(meter, tone, 2.0f);
    // 사인파의 RMS는 진폭 나누기 √2다.
    CHECK(Near(meter.Levels()[0].rms, 0.5f * 0.7071f, 0.02f));
    CHECK(Near(meter.Levels()[1].rms, 0.25f * 0.7071f, 0.01f));
    CHECK(Near(meter.Levels()[0].heldPeak, 0.5f, 0.005f));
    CHECK(Near(meter.Levels()[1].heldPeak, 0.25f, 0.005f));
    CHECK(Near(meter.Levels()[0].peak, 0.5f, 0.01f));

    // 무음이 되면 최대는 내려오고, 머무는 최대는 4초 뒤에 내려온다.
    ToneSource silence({}, {});
    Feed(meter, silence, 3.0f);
    CHECK(meter.Levels()[0].peak < 0.001f && meter.Levels()[0].rms < 0.001f);
    CHECK(Near(meter.Levels()[0].heldPeak, 0.5f, 0.005f));
    Feed(meter, silence, 1.1f);
    CHECK(meter.Levels()[0].heldPeak < 0.001f);
    meter.Clear();
    CHECK(meter.Levels().IsEmpty());
}

TEST(EditorAudio_SoundMeterHoldFallsToLaterPeak) {
    SystemAllocator allocator;
    editor::SoundMeter meter(allocator);
    REQUIRE(meter.Reset(2, Rate));
    ToneSource loud({0.8f, 1000.0f}, {0.8f, 1000.0f});
    Feed(meter, loud, 0.1f);
    ToneSource quiet({0.2f, 1000.0f}, {0.2f, 1000.0f});
    Feed(meter, quiet, 3.8f);
    CHECK(Near(meter.Levels()[0].heldPeak, 0.8f, 0.01f));
    Feed(meter, quiet, 0.3f);
    CHECK(Near(meter.Levels()[0].heldPeak, 0.2f, 0.01f));
}

TEST(EditorAudio_SoundMeterRemembersClipping) {
    SystemAllocator allocator;
    editor::SoundMeter meter(allocator);
    REQUIRE(meter.Reset(2, Rate));
    // 0 dB에 닿기만 한 것은 넘은 것이 아니다.
    ToneSource loud({1.2f, 1000.0f}, {1.0f, 1000.0f});
    Feed(meter, loud, 0.1f);
    CHECK(meter.Levels()[0].hasClipped && !meter.Levels()[1].hasClipped);
    ToneSource silence({}, {});
    Feed(meter, silence, 5.0f);
    CHECK(meter.Levels()[0].hasClipped && meter.Levels()[0].heldPeak < 0.001f);
    REQUIRE(meter.Reset(2, Rate));
    CHECK(!meter.Levels()[0].hasClipped);
}

TEST(EditorAudio_SoundOscilloscopeTrigger) {
    SystemAllocator allocator;
    editor::SoundOscilloscope scope(allocator);
    CHECK(scope.WindowFrames() == 0 && scope.Sample(0, 0) == 0.0f);
    REQUIRE(scope.Reset(2, Rate));
    CHECK(scope.WindowFrames() == 480 && !scope.IsTriggered());

    // 440 Hz는 블록과 맞아떨어지지 않아 trigger가 없으면 창마다 시작이 다르다.
    ToneSource tone({0.5f, 440.0f}, {0.25f, 440.0f});
    for (const SoundScopeTrigger trigger :
         {SoundScopeTrigger::Rising, SoundScopeTrigger::Falling}) {
        scope.SetSettings({.trigger = trigger, .threshold = 0.25f});
        for (uint32 block = 0; block < 40; ++block) {
            scope.Process(tone.Next(), Block);
            if (block < 4) {
                continue;
            }

            const float first = scope.Sample(0, 0);
            const float next = scope.Sample(0, 1);
            CHECK(scope.IsTriggered());
            // 한 표본 동안 가장 크게 변하는 양은 약 0.029다.
            CHECK(trigger == SoundScopeTrigger::Rising ? first >= 0.25f && first < 0.28f
                                                       : first <= 0.25f && first > 0.22f);
            CHECK(trigger == SoundScopeTrigger::Rising ? next > first : next < first);
            // 두 채널은 같은 순간이다.
            CHECK(Near(scope.Sample(1, 0), first * 0.5f, 0.001f));
        }
    }

    // 닿지 않는 기준값이면 가장 최근 창이다.
    scope.SetSettings({.threshold = 0.9f});
    const float* const* last = tone.Next();
    scope.Process(last, Block);
    CHECK(!scope.IsTriggered());
    CHECK(scope.Sample(0, 479) == last[0][Block - 1] && scope.Sample(0, 0) == last[0][Block - 480]);
    CHECK(scope.Sample(0, 480) == 0.0f && scope.Sample(2, 0) == 0.0f);
}

// 창 앞 50 ms(긴 창이면 창 하나)까지만 찾는다.
TEST(EditorAudio_SoundOscilloscopeForgetsOldTriggers) {
    SystemAllocator allocator;
    editor::SoundOscilloscope scope(allocator);
    REQUIRE(scope.Reset(1, Rate));
    scope.SetSettings({.windowMs = 10.0f, .threshold = 0.25f});
    float samples[Rate / 1000] = {};
    const float* const channels[] = {samples};
    // 한 표본만 기준값을 넘고 1 ms씩 앞으로 밀려난다.
    bool same = true;
    for (uint32 age = 1; age <= 100; ++age) {
        samples[0] = age == 1 ? 0.5f : 0.0f;
        scope.Process(channels, Rate / 1000);
        // 창이 다 차려면 10 ms가 지나야 한다.
        const bool found = age >= 10 && age < 60;
        same = same && scope.IsTriggered() == found && scope.Sample(0, 0) == (found ? 0.5f : 0.0f);
    }

    CHECK(same);
    // 긴 창은 창 하나만큼 앞을 찾는다. 소리는 이제 100 ms 앞에 있다.
    scope.SetSettings({.windowMs = 60.0f, .threshold = 0.25f});
    CHECK(scope.IsTriggered() && scope.Sample(0, 0) == 0.5f);
}

TEST(EditorAudio_SoundOscilloscopeFitsSettings) {
    SystemAllocator allocator;
    editor::SoundOscilloscope scope(allocator);
    CHECK(scope.SetSettings({.windowMs = 500.0f, .threshold = 3.0f}));
    CHECK(scope.Settings().windowMs == editor::MaxScopeWindowMs);
    CHECK(scope.Settings().threshold == 1.0f);
    CHECK(!scope.SetSettings({.windowMs = 500.0f, .threshold = 3.0f}));
    const float nan = platform::PlatformMath::QuietNaN<float>();
    CHECK(scope.SetSettings({.windowMs = nan, .threshold = nan}));
    CHECK(scope.Settings() == editor::SoundOscilloscopeSettings{});
    CHECK(!scope.SetSettings({.windowMs = nan, .threshold = nan}));
}

TEST(EditorAudio_SoundOscilloscopeWindow) {
    SystemAllocator allocator;
    editor::SoundOscilloscope scope(allocator);
    scope.SetSettings({.windowMs = 1000.0f, .trigger = SoundScopeTrigger::None});
    REQUIRE(scope.Reset(1, Rate));
    CHECK(scope.WindowFrames() == Rate / 10);
    scope.SetSettings({.windowMs = 0.0f, .trigger = SoundScopeTrigger::None});
    CHECK(scope.WindowFrames() == Rate / 1000);

    // 링보다 긴 묶음은 끝부분만 남는다.
    constexpr uint32 Frames = Rate;
    Array<float> ramp(allocator);
    REQUIRE(ramp.TryResize(Frames));
    for (uint32 frame = 0; frame < Frames; ++frame) {
        ramp[frame] = static_cast<float>(frame) / static_cast<float>(Frames);
    }

    const float* const channels[] = {ramp.Data()};
    scope.Process(channels, Frames);
    bool same = true;
    for (uint32 frame = 0; frame < scope.WindowFrames(); ++frame) {
        same = same && scope.Sample(0, frame) == ramp[Frames - scope.WindowFrames() + frame];
    }

    CHECK(same);
}

TEST(EditorAudio_SoundSpectrumPeaks) {
    SystemAllocator allocator;
    editor::SoundSpectrum spectrum(allocator);
    CHECK(spectrum.Bands().IsEmpty());
    REQUIRE(spectrum.Reset(2, Rate));
    REQUIRE(spectrum.Bands().Size() == editor::SpectrumBandCount);
    CHECK(spectrum.TopHz() == editor::SpectrumMaxHz);
    for (const float hertz : {60.0f, 1000.0f, 9000.0f}) {
        REQUIRE(spectrum.Reset(2, Rate));
        // 왼쪽만 울려도 그 채널의 크기다.
        ToneSource tone({0.5f, hertz}, {});
        Feed(spectrum, tone, 0.2f);
        const uint32 band = LoudestBand(spectrum);
        const float ratio = spectrum.BandHz(band) / hertz;
        CHECK(ratio > 0.9f && ratio < 1.1f);
        // Hann 창의 골 손실은 최대 1.42 dB다.
        CHECK(spectrum.Bands()[band] > 0.5f * 0.84f && spectrum.Bands()[band] < 0.51f);
        // 두 옥타브 위는 조용하다.
        const uint32 above = band + 26;
        CHECK(above >= editor::SpectrumBandCount || spectrum.Bands()[above] < 0.01f);
    }
}

TEST(EditorAudio_SoundSpectrumFallsSlowly) {
    SystemAllocator allocator;
    editor::SoundSpectrum spectrum(allocator);
    REQUIRE(spectrum.Reset(2, Rate));
    ToneSource tone({0.5f, 1000.0f}, {0.5f, 1000.0f});
    Feed(spectrum, tone, 0.2f);
    const uint32 band = LoudestBand(spectrum);
    const float before = spectrum.Bands()[band];
    ToneSource silence({}, {});
    // 소리가 분석 창에서 빠진 뒤로 300 ms마다 1/e로 준다.
    Feed(spectrum, silence, 0.1f);
    const float early = spectrum.Bands()[band];
    CHECK(early < before && early > 0.0f);
    Feed(spectrum, silence, 0.3f);
    const float ratio = spectrum.Bands()[band] / early;
    CHECK(ratio > 0.33f && ratio < 0.40f);

    // 낮은 표본율이면 위 끝이 그 절반이다.
    REQUIRE(spectrum.Reset(1, 16000));
    CHECK(spectrum.TopHz() == 8000.0f);
    CHECK(spectrum.BandHz(editor::SpectrumBandCount - 1) < 8000.0f);
}

TEST(EditorAudio_SoundSpectrogramHistory) {
    SystemAllocator allocator;
    editor::SoundAnalyzers analyzers(allocator);
    CHECK(analyzers.Spectrogram().IsEmpty());
    REQUIRE(analyzers.Reset(2, Rate));
    const editor::SoundSpectrogram& history = analyzers.Spectrogram();
    REQUIRE(!history.IsEmpty());
    constexpr uint32 Newest = editor::SpectrogramColumnCount - 1;
    CHECK(Near(history.Seconds(), 5.46f, 0.01f) && history.Level(Newest, 0) == 0);

    // 묶음의 크기와 상관없이 512 frame마다 한 줄이다.
    ToneSource tone({0.5f, 1000.0f}, {0.5f, 1000.0f});
    float* const* samples = tone.Next();
    uint64 revision = history.Revision();
    analyzers.Process(samples, 300);
    CHECK(history.Revision() == revision);
    analyzers.Process(samples, 212);
    CHECK(history.Revision() == revision + 1);
    Array<float> longer(allocator);
    REQUIRE(longer.TryResize(Block * 4));
    float* const both[] = {longer.Data(), longer.Data()};
    revision = history.Revision();
    analyzers.Process(both, Block * 4);
    CHECK(history.Revision() == revision + 4);

    // 새 줄은 오른쪽 끝에 서고 옛 줄은 왼쪽으로 밀린다.
    REQUIRE(analyzers.Reset(2, Rate));
    Feed(analyzers, tone, 0.2f);
    const uint32 band = LoudestBand(analyzers.Spectrum());
    CHECK(history.Level(Newest, band) > 200 && history.Level(Newest, band + 30) < 60);
    CHECK(history.Level(0, band) == 0);
    ToneSource silence({}, {});
    Feed(analyzers, silence, 0.2f);
    CHECK(history.Level(Newest, band) == 0);
    CHECK(history.Level(Newest - 20, band) > 200);

    // 소리가 끝나도 이력은 남는다.
    analyzers.Clear();
    CHECK(!history.IsEmpty() && history.Level(Newest - 20, band) > 200);
}

TEST(EditorAudio_SoundVectorscopeWindow) {
    SystemAllocator allocator;
    editor::SoundAnalyzers analyzers(allocator);
    REQUIRE(analyzers.Reset(2, Rate));
    ToneSource tone({0.5f, 440.0f}, {0.25f, 440.0f});
    Feed(analyzers, tone, 0.1f);
    const editor::SoundOscilloscope& scope = analyzers.Vectorscope();
    CHECK(scope.WindowFrames() == Rate * 30 / 1000 && !scope.IsTriggered());
    CHECK(Near(scope.Sample(1, 100), scope.Sample(0, 100) * 0.5f, 0.001f));
    // 오실로스코프의 설정은 건드리지 않는다.
    analyzers.SetScopeSettings({.windowMs = 5.0f});
    CHECK(scope.WindowFrames() == Rate * 30 / 1000);
}

TEST(EditorAudio_SoundAnalyzersKeepLoudness) {
    SystemAllocator allocator;
    editor::SoundAnalyzers analyzers(allocator);
    REQUIRE(analyzers.Reset(2, Rate));
    ToneSource tone({0.5f, 1000.0f}, {0.5f, 1000.0f});
    Feed(analyzers, tone, 1.0f);
    REQUIRE(analyzers.Loudness().Values().integrated.HasValue());
    const float integrated = *analyzers.Loudness().Values().integrated;
    // 끝난 소리의 값은 다음 Reset까지 남는다.
    analyzers.Clear();
    CHECK(analyzers.Loudness().Values().integrated == Optional<float>(integrated));
    analyzers.RestartLoudness();
    CHECK(!analyzers.Loudness().Values().integrated);
    REQUIRE(analyzers.Reset(2, Rate));
    Feed(analyzers, tone, 1.0f);
    CHECK(analyzers.Loudness().Values().integrated.HasValue());
    analyzers.BeginLoudness();
    CHECK(!analyzers.Loudness().Values().integrated);
}

TEST(EditorAudio_SoundAnalyzersCleanSamples) {
    SystemAllocator allocator;
    editor::SoundAnalyzers analyzers(allocator);
    CHECK(analyzers.IsSilent() && analyzers.Channels() == 0);
    ToneSource tone({0.5f, 1000.0f}, {0.5f, 1000.0f});
    // 채널이 없으면 할 일이 없다.
    analyzers.Process(tone.Next(), Block);
    CHECK(analyzers.Meter().Levels().IsEmpty());

    REQUIRE(analyzers.Reset(2, Rate));
    const uint64 revision = analyzers.Revision();
    float* const* samples = tone.Next();
    samples[0][10] = platform::PlatformMath::QuietNaN<float>();
    analyzers.Process(samples, Block);
    CHECK(analyzers.Revision() != revision && !analyzers.IsSilent());
    Feed(analyzers, tone, 0.2f);
    CHECK(math::IsFinite(analyzers.Meter().Levels()[0].rms));
    CHECK(math::IsFinite(analyzers.Spectrum().Bands()[LoudestBand(analyzers.Spectrum())]));
    CHECK(analyzers.Spectrum().Bands()[LoudestBand(analyzers.Spectrum())] > 0.4f);

    ToneSource silence({}, {});
    Feed(analyzers, silence, 5.0f);
    CHECK(analyzers.IsSilent());

    // 끈 Spectrum은 무음이고, 다시 켜면 그때부터 잰다.
    analyzers.SetAnalyzesSpectrum(false);
    Feed(analyzers, tone, 0.2f);
    CHECK(analyzers.Spectrum().Bands()[LoudestBand(analyzers.Spectrum())] == 0.0f);
    CHECK(analyzers.Meter().Levels()[0].rms > 0.1f);
    analyzers.SetAnalyzesSpectrum(true);
    Feed(analyzers, tone, 0.2f);
    CHECK(analyzers.Spectrum().Bands()[LoudestBand(analyzers.Spectrum())] > 0.4f);
    analyzers.Clear();
    CHECK(analyzers.Channels() == 0 && analyzers.Spectrum().Bands().IsEmpty() &&
          analyzers.Oscilloscope().WindowFrames() == 0);
}

} // namespace sound_analyzer_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
