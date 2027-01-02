#include "AudioTestSupport.h"

#include <Audio/AudioEffect.h>
#include <Audio/Biquad.h>
#include <Base/InitializerList.h>
#include <Audio/DynamicsProcessor.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AU7g1a 버스 효과 DSP 시험이다(Docs/Design/AudioSystem 3.47.7절): biquad 열 가지의 주파수
// 응답(식으로 단언 — 계수를 같은 식으로 다시 쓰지 않는다), 자르기·무음 계수·비유한 회복·블록 분할
// 불변, EQ 효과, dynamics 외부 key·key gain·shelf·audition, delay 정수·분수·옮김·하한·상한, 무할당,
// 값 검사.
using namespace rocks;
namespace audio_effect_tests_file {

using namespace rocks::audio;
using namespace rocks::audio::audiotest;
using platform::PlatformMath;

namespace {

constexpr uint32 Rate = 48000;
constexpr uint32 Frames = 1024;
// 응답 비교 허용치(선형 크기)다.
constexpr double ResponseTolerance = 1.0e-3;

// 계수의 주파수 응답 크기 |H(e^jω)|다(double).
double Magnitude(const BiquadCoefficients& c, double frequency) noexcept {
    const double omega = math::TwoPi<double> * frequency / Rate;
    const double cos1 = PlatformMath::Cos(omega);
    const double sin1 = PlatformMath::Sin(omega);
    const double cos2 = PlatformMath::Cos(2.0 * omega);
    const double sin2 = PlatformMath::Sin(2.0 * omega);
    // H = (b0 + b1 z⁻¹ + b2 z⁻²) / (1 + a1 z⁻¹ + a2 z⁻²), z⁻ᵏ = cos kω − j sin kω.
    const double numeratorReal = c.b0 + c.b1 * cos1 + c.b2 * cos2;
    const double numeratorImag = -(c.b1 * sin1 + c.b2 * sin2);
    const double denominatorReal = 1.0 + c.a1 * cos1 + c.a2 * cos2;
    const double denominatorImag = -(c.a1 * sin1 + c.a2 * sin2);
    const double numerator = numeratorReal * numeratorReal + numeratorImag * numeratorImag;
    const double denominator =
        denominatorReal * denominatorReal + denominatorImag * denominatorImag;
    return PlatformMath::Sqrt(numerator / denominator);
}

bool Near(double actual, double expected) noexcept {
    return math::Abs(actual - expected) <= ResponseTolerance;
}

double DecibelsToAmplitude(double decibels) noexcept {
    return PlatformMath::Pow(10.0, decibels / 20.0);
}

AudioEffectParams EqParams(uint32 bands) noexcept {
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Eq);
    params.eq.bandCount = bands;
    return params;
}

UniquePtr<AudioEffect> MakeEffect(const AudioEffectParams& params, uint32 channels,
                                  Allocator& allocator) noexcept {
    auto created = CreateAudioEffect(params, Rate, channels, MaxBlockFrames, allocator);
    if (!created) {
        platform::Fatal("Audio effect test effect was rejected");
    }

    return Move(created.Value());
}

// 살아 있는 할당 수를 세는 래퍼다.
class CountingAllocator final : public Allocator {
public:
    explicit CountingAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        ++allocations;
        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    void TrimMemory() noexcept override {
        inner_.TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        inner_.MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        inner_.MarkThreadActive();
    }

    uint32 allocations = 0;

private:
    Allocator& inner_;
};

// 첫 frame만 1인 임펄스다.
void FillImpulse(const PlanarView& view) noexcept {
    Fill(view, 0.0f);
    for (uint32 channel = 0; channel < view.channelCount; ++channel) {
        view.channels[channel][0] = 1.0f;
    }
}

} // namespace

// biquad 응답(3.47.2절): 종류마다 알려진 점의 크기가 식과 같다(PEQ 중심 = 이득, shelf 끝 = 이득,
// LPF DC = 1, HPF DC = 0, notch 중심 = 0, bandpass 중심 = 1, all-pass = 1, Butterworth 차단 = −3
// dB).
TEST(Audio_Biquad_FrequencyResponses) {
    constexpr double Center = 1000.0;
    constexpr float GainDb = 9.0f;
    const double gain = DecibelsToAmplitude(GainDb);
    const BiquadCoefficients peq =
        ComputeBiquad(BiquadType::ParametricEq, Rate, Center, 1.0f, GainDb);
    CHECK(Near(Magnitude(peq, Center), gain));
    CHECK(Near(Magnitude(peq, 20.0), 1.0));
    const BiquadCoefficients low = ComputeBiquad(BiquadType::LowShelf, Rate, Center, 1.0f, GainDb);
    CHECK(Near(Magnitude(low, 1.0), gain));
    CHECK(Near(Magnitude(low, 20000.0), 1.0));
    const BiquadCoefficients high =
        ComputeBiquad(BiquadType::HighShelf, Rate, Center, 1.0f, GainDb);
    CHECK(Near(Magnitude(high, Rate / 2.0), gain));
    CHECK(Near(Magnitude(high, 1.0), 1.0));
    const BiquadCoefficients lowpass = ComputeBiquad(BiquadType::Lowpass, Rate, Center, 1.0f, 0.0f);
    CHECK(Near(Magnitude(lowpass, 0.0), 1.0));
    CHECK(Magnitude(lowpass, 20000.0) < 0.01);
    const BiquadCoefficients highpass =
        ComputeBiquad(BiquadType::Highpass, Rate, Center, 1.0f, 0.0f);
    CHECK(Near(Magnitude(highpass, 0.0), 0.0));
    CHECK(Near(Magnitude(highpass, Rate / 2.0), 1.0));
    const BiquadCoefficients notch = ComputeBiquad(BiquadType::Notch, Rate, Center, 1.0f, 0.0f);
    CHECK(Near(Magnitude(notch, Center), 0.0));
    const BiquadCoefficients band = ComputeBiquad(BiquadType::Bandpass, Rate, Center, 1.0f, 0.0f);
    CHECK(Near(Magnitude(band, Center), 1.0));
    const BiquadCoefficients allPass = ComputeBiquad(BiquadType::AllPass, Rate, Center, 1.0f, 0.0f);
    CHECK(Near(Magnitude(allPass, 100.0), 1.0) && Near(Magnitude(allPass, 10000.0), 1.0));
    // Butterworth(UE 식 — 아날로그 원형 1/(s² + √2·(1/Q)·s + 1)의 쌍선형 변환): DC·나이퀴스트 1,
    // 차단에서 1/(√2·(1/Q)), 1/Q = 2·sinh(½·ln2·BW·ω/sin ω).
    constexpr float Bandwidth = 1.0f;
    const double omega = math::TwoPi<double> * Center / Rate;
    const double oneOverQ = 2.0 * PlatformMath::Sinh(0.5 * 0.69314718055994530942 * Bandwidth *
                                                     omega / PlatformMath::Sin(omega));
    const double atCutoff = 1.0 / (1.41421356237309504880 * oneOverQ);
    const BiquadCoefficients butterLow =
        ComputeBiquad(BiquadType::ButterworthLowpass, Rate, Center, Bandwidth, 0.0f);
    CHECK(Near(Magnitude(butterLow, 0.0), 1.0));
    CHECK(Near(Magnitude(butterLow, Center), atCutoff));
    const BiquadCoefficients butterHigh =
        ComputeBiquad(BiquadType::ButterworthHighpass, Rate, Center, Bandwidth, 0.0f);
    CHECK(Near(Magnitude(butterHigh, Rate / 2.0), 1.0));
    CHECK(Near(Magnitude(butterHigh, Center), atCutoff));
}

// 자르기·무음 계수(3.47.2절): 주파수는 [5, 0.9·fs/2]로 자른다. rate 0·비유한 값은 무음 계수다.
TEST(Audio_Biquad_ClampAndSilence) {
    const auto same = [](const BiquadCoefficients& left, const BiquadCoefficients& right) {
        return left.b0 == right.b0 && left.b1 == right.b1 && left.b2 == right.b2 &&
               left.a1 == right.a1 && left.a2 == right.a2;
    };

    CHECK(same(ComputeBiquad(BiquadType::Lowpass, Rate, 1.0f, 1.0f, 0.0f),
               ComputeBiquad(BiquadType::Lowpass, Rate, MinBiquadFrequency, 1.0f, 0.0f)));
    CHECK(same(ComputeBiquad(BiquadType::Lowpass, Rate, 30000.0f, 1.0f, 0.0f),
               ComputeBiquad(BiquadType::Lowpass, Rate, MaxBiquadNyquistRatio * (Rate / 2.0f), 1.0f,
                             0.0f)));
    const BiquadCoefficients silent = ComputeBiquad(BiquadType::Lowpass, 0, 1000.0f, 1.0f, 0.0f);
    CHECK(silent.b0 == 0.0f && silent.b1 == 0.0f && silent.b2 == 0.0f && silent.a1 == 0.0f &&
          silent.a2 == 0.0f);
    const BiquadCoefficients nan = ComputeBiquad(BiquadType::ParametricEq, Rate, 1000.0f, 1.0f,
                                                 PlatformMath::QuietNaN<float>());
    CHECK(nan.b0 == 0.0f);
}

// 처리(3.47.2절): 블록을 나눠도 출력이 bit까지 같다. 비유한 입력으로 상태가 망가지면 그 블록 뒤
// 되돌아 다음 블록은 유한하다.
TEST(Audio_Biquad_BlockSplitAndRecovery) {
    SystemAllocator allocator;
    RandomStream random(7);
    PlanarBuffer whole = MakeBuffer(2, Frames, allocator);
    FillRandom(whole.View(Frames), random);
    PlanarBuffer split = MakeBuffer(2, Frames, allocator);
    for (uint32 channel = 0; channel < 2; ++channel) {
        for (uint32 frame = 0; frame < Frames; ++frame) {
            split.View(Frames).channels[channel][frame] =
                whole.View(Frames).channels[channel][frame];
        }
    }

    Biquad one(2);
    one.SetParameters(BiquadType::ParametricEq, Rate, 2000.0f, 0.5f, -6.0f);
    one.Process(whole.View(Frames));
    Biquad parts(2);
    parts.SetParameters(BiquadType::ParametricEq, Rate, 2000.0f, 0.5f, -6.0f);
    parts.Process(split.View(Frames).Slice(0, 100));
    parts.Process(split.View(Frames).Slice(100, 700));
    parts.Process(split.View(Frames).Slice(800, Frames - 800));
    CHECK(BitEqual(whole.View(Frames), split.View(Frames)));

    PlanarBuffer broken = MakeBuffer(1, 64, allocator);
    Fill(broken.View(64), 0.5f);
    broken.View(64).channels[0][10] = PlatformMath::Infinity<float>();
    Biquad filter(1);
    filter.SetParameters(BiquadType::Lowpass, Rate, 1000.0f, 1.0f, 0.0f);
    filter.Process(broken.View(64));
    Fill(broken.View(64), 0.5f);
    filter.Process(broken.View(64));
    bool finite = true;
    for (uint32 frame = 0; frame < 64; ++frame) {
        finite = finite && math::IsFinite(broken.View(64).channels[0][frame]);
    }

    CHECK(finite);
}

// EQ 효과(3.47.4절): 0 dB 밴드는 항등(허용 오차), 켠 밴드 하나·둘은 biquad 차례 적용과 bit까지
// 같다, 끈 밴드는 영향이 없다, mono·3채널 모두 처리한다.
TEST(Audio_EqEffect_Bands) {
    SystemAllocator allocator;
    RandomStream random(11);
    for (const uint32 channels : {1u, 2u, 3u}) {
        PlanarBuffer input = MakeBuffer(channels, Frames, allocator);
        FillRandom(input.View(Frames), random);
        PlanarBuffer output = MakeBuffer(channels, Frames, allocator);
        PlanarBuffer expected = MakeBuffer(channels, Frames, allocator);

        AudioEffectParams params = EqParams(2);
        params.eq.bands[0] = {true, 300.0f, 1.0f, 6.0f};
        params.eq.bands[1] = {true, 5000.0f, 0.5f, -9.0f};
        UniquePtr<AudioEffect> eq = MakeEffect(params, channels, allocator);
        eq->Process(input.View(Frames), nullptr, output.View(Frames));
        Biquad first(channels);
        first.SetParameters(BiquadType::ParametricEq, Rate, 300.0f, 1.0f, 6.0f);
        Biquad second(channels);
        second.SetParameters(BiquadType::ParametricEq, Rate, 5000.0f, 0.5f, -9.0f);
        for (uint32 channel = 0; channel < channels; ++channel) {
            for (uint32 frame = 0; frame < Frames; ++frame) {
                expected.View(Frames).channels[channel][frame] =
                    input.View(Frames).channels[channel][frame];
            }
        }

        first.Process(expected.View(Frames));
        second.Process(expected.View(Frames));
        CHECK(BitEqual(output.View(Frames), expected.View(Frames)));

        // 끈 밴드(큰 이득)는 영향이 없다 — 복사다.
        AudioEffectParams disabled = EqParams(1);
        disabled.eq.bands[0] = {false, 1000.0f, 1.0f, 18.0f};
        UniquePtr<AudioEffect> off = MakeEffect(disabled, channels, allocator);
        off->Process(input.View(Frames), nullptr, output.View(Frames));
        CHECK(BitEqual(output.View(Frames), input.View(Frames)));

        // 0 dB 밴드는 항등이다(반올림 오차 안).
        AudioEffectParams flat = EqParams(1);
        flat.eq.bands[0] = {true, 1000.0f, 1.0f, 0.0f};
        UniquePtr<AudioEffect> unity = MakeEffect(flat, channels, allocator);
        unity->Process(input.View(Frames), nullptr, output.View(Frames));
        bool near = true;
        for (uint32 channel = 0; channel < channels; ++channel) {
            for (uint32 frame = 0; frame < Frames; ++frame) {
                near = near && math::Abs(output.View(Frames).channels[channel][frame] -
                                         input.View(Frames).channels[channel][frame]) < 1.0e-5f;
            }
        }

        CHECK(near);
    }
}

// dynamics key 회귀(3.47.4절): key null이면 지금 출력과 bit까지 같고, 효과는 처리기와 같다.
TEST(Audio_DynamicsKey_NullKeyMatchesSelfKey) {
    SystemAllocator allocator;
    RandomStream random(13);
    PlanarBuffer a = MakeBuffer(2, Frames, allocator);
    FillRandom(a.View(Frames), random);
    PlanarBuffer b = MakeBuffer(2, Frames, allocator);
    PlanarBuffer c = MakeBuffer(2, Frames, allocator);
    for (uint32 channel = 0; channel < 2; ++channel) {
        for (uint32 frame = 0; frame < Frames; ++frame) {
            b.View(Frames).channels[channel][frame] = a.View(Frames).channels[channel][frame];
        }
    }

    const AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Dynamics);
    auto first = DynamicsProcessor::TryCreate(Rate, 2, params.dynamics.settings, allocator);
    auto second = DynamicsProcessor::TryCreate(Rate, 2, params.dynamics.settings, allocator);
    REQUIRE(first && second);
    UniquePtr<AudioEffect> effect = MakeEffect(params, 2, allocator);
    effect->Process(a.View(Frames), nullptr, c.View(Frames));
    first.Value().Process(a.View(Frames));
    second.Value().Process(b.View(Frames), nullptr);
    CHECK(BitEqual(a.View(Frames), b.View(Frames)));
    CHECK(BitEqual(a.View(Frames), c.View(Frames)));
}

// 외부 key(3.47.4절): 조용한 입력도 큰 key가 이득을 정해 줄어든다. key gain은 외부 key에만 걸려,
// 아주 낮추면 줄이지 않는다. key 채널이 입력보다 많으면 입력 채널 수만 쓴다.
TEST(Audio_DynamicsKey_ExternalKeyAndGain) {
    SystemAllocator allocator;
    DynamicsSettings settings = MakeAudioEffectParams(AudioEffectKind::Dynamics).dynamics.settings;
    settings.thresholdDb = -20.0f;
    settings.ratio = 4.0f;
    settings.lookaheadMs = 0.0f;
    const float quiet = 0.05f;
    const auto run = [&](const DynamicsSettings& used, const PlanarConstView* key) noexcept {
        auto made = DynamicsProcessor::TryCreate(Rate, 2, used, allocator);
        if (!made) {
            platform::Fatal("Audio effect test dynamics was rejected");
        }

        PlanarBuffer buffer = MakeBuffer(2, Frames, allocator);
        Fill(buffer.View(Frames), quiet);
        made.Value().Process(buffer.View(Frames), key);
        return buffer.View(Frames).channels[0][Frames - 1];
    };

    PlanarBuffer loud = MakeBuffer(3, Frames, allocator);
    Fill(loud.View(Frames), 1.0f);
    const PlanarConstView loudKey = loud.View(Frames);
    const float self = run(settings, nullptr);
    const float keyed = run(settings, &loudKey);
    CHECK(math::Abs(self - quiet) < 1.0e-6f);
    CHECK(keyed < quiet * 0.5f);
    // key gain은 자기 key에는 걸리지 않는다.
    DynamicsSettings lowered = settings;
    lowered.keyGainDb = -60.0f;
    CHECK(run(lowered, nullptr) == self);
    CHECK(math::Abs(run(lowered, &loudKey) - quiet) < 1.0e-6f);
    // 3채널 key는 앞 2채널만 쓴다 — 2채널 key와 같다.
    PlanarBuffer twoChannels = MakeBuffer(2, Frames, allocator);
    Fill(twoChannels.View(Frames), 1.0f);
    const PlanarConstView twoKey = twoChannels.View(Frames);
    CHECK(run(settings, &twoKey) == keyed);
}

// key shelf·audition(3.47.4절): shelf는 key만 바꾼다(같은 shelf를 손으로 건 외부 key와 bit까지 같다
// — 입력 경로는 거르지 않는다). audition은 key를 출력하고 key 채널 밖은 0이다.
TEST(Audio_DynamicsKey_ShelfAndAudition) {
    SystemAllocator allocator;
    RandomStream random(17);
    DynamicsSettings settings = MakeAudioEffectParams(AudioEffectKind::Dynamics).dynamics.settings;
    settings.thresholdDb = -30.0f;
    settings.ratio = 8.0f;
    PlanarBuffer source = MakeBuffer(2, Frames, allocator);
    FillRandom(source.View(Frames), random);
    const auto copyOf = [&](const PlanarConstView& view) noexcept {
        PlanarBuffer copy = MakeBuffer(view.channelCount, Frames, allocator);
        for (uint32 channel = 0; channel < view.channelCount; ++channel) {
            for (uint32 frame = 0; frame < Frames; ++frame) {
                copy.View(Frames).channels[channel][frame] = view.channels[channel][frame];
            }
        }

        return copy;
    };

    DynamicsSettings shelved = settings;
    shelved.keyLowShelf = {true, 2000.0f, -40.0f};
    auto withShelf = DynamicsProcessor::TryCreate(Rate, 2, shelved, allocator);
    auto manual = DynamicsProcessor::TryCreate(Rate, 2, settings, allocator);
    REQUIRE(withShelf && manual);
    PlanarBuffer a = copyOf(source.View(Frames));
    withShelf.Value().Process(a.View(Frames));
    PlanarBuffer key = copyOf(source.View(Frames));
    Biquad shelf(2);
    shelf.SetParameters(BiquadType::LowShelf, Rate, 2000.0f, 2.0f, -40.0f);
    shelf.Process(key.View(Frames));
    PlanarBuffer b = copyOf(source.View(Frames));
    const PlanarConstView keyView = key.View(Frames);
    manual.Value().Process(b.View(Frames), &keyView);
    CHECK(BitEqual(a.View(Frames), b.View(Frames)));

    DynamicsSettings audition = settings;
    audition.keyAudition = true;
    auto auditioned = DynamicsProcessor::TryCreate(Rate, 2, audition, allocator);
    REQUIRE(auditioned);
    PlanarBuffer mono = MakeBuffer(1, Frames, allocator);
    FillRandom(mono.View(Frames), random);
    PlanarBuffer out = copyOf(source.View(Frames));
    const PlanarConstView monoKey = mono.View(Frames);
    auditioned.Value().Process(out.View(Frames), &monoKey);
    bool keyCopied = true;
    bool silent = true;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        keyCopied = keyCopied && out.View(Frames).channels[0][frame] == monoKey.channels[0][frame];
        silent = silent && out.View(Frames).channels[1][frame] == 0.0f;
    }

    CHECK(keyCopied && silent);
}

// delay(3.47.4절): 정수 지연은 임펄스를 d frame 민다, 분수 지연은 Lerp(앞 frame에 frac), 길이
// 변화는 interpolation frame에 걸쳐 frame마다 선형으로 옮긴다(채널 수와 무관), 하한 0.4 ms, 상한
// 자르기.
TEST(Audio_DelayEffect_DelaysAndInterpolates) {
    SystemAllocator allocator;
    PlanarBuffer input = MakeBuffer(1, Frames, allocator);
    PlanarBuffer output = MakeBuffer(1, Frames, allocator);
    // 정수: 10 ms = 480 frame.
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Delay);
    params.delay.delayMs = 10.0f;
    UniquePtr<AudioEffect> integral = MakeEffect(params, 1, allocator);
    FillImpulse(input.View(Frames));
    integral->Process(input.View(Frames), nullptr, output.View(Frames));
    bool shifted = true;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        shifted = shifted && output.View(Frames).channels[0][frame] == (frame == 480 ? 1.0f : 0.0f);
    }

    CHECK(shifted);
    // 분수: 480.5 frame — 임펄스가 두 frame에 1 − frac·frac로 나뉜다.
    params.delay.delayMs = 480.5f / 48.0f;
    UniquePtr<AudioEffect> fractional = MakeEffect(params, 1, allocator);
    fractional->Process(input.View(Frames), nullptr, output.View(Frames));
    const float at = output.View(Frames).channels[0][480];
    const float next = output.View(Frames).channels[0][481];
    CHECK(math::Abs(at + next - 1.0f) < 1.0e-6f && math::Abs(next - 0.5f) < 1.0e-3f);
    // 하한: 0 ms는 0.4 ms(19.2 frame)다.
    params.delay.delayMs = 0.0f;
    UniquePtr<AudioEffect> floor = MakeEffect(params, 1, allocator);
    floor->Process(input.View(Frames), nullptr, output.View(Frames));
    CHECK(math::Abs(output.View(Frames).channels[0][20] - 0.2f) < 1.0e-3f);
    // 상한: 최대 10 ms면 20 ms도 480 frame이다.
    params.delay.maximumDelayMs = 10.0f;
    params.delay.delayMs = 20.0f;
    UniquePtr<AudioEffect> capped = MakeEffect(params, 1, allocator);
    capped->Process(input.View(Frames), nullptr, output.View(Frames));
    CHECK(output.View(Frames).channels[0][480] == 1.0f);

    // 옮김: 램프 입력 y = n − d(n)이라 지연 궤적을 그대로 읽는다. 1채널·2채널이 같다.
    for (const uint32 channels : {1u, 2u}) {
        AudioEffectParams moving = MakeAudioEffectParams(AudioEffectKind::Delay);
        moving.delay.delayMs = 10.0f;
        moving.delay.interpolationMs = 10.0f;
        UniquePtr<AudioEffect> delay = MakeEffect(moving, channels, allocator);
        PlanarBuffer ramp = MakeBuffer(channels, Frames, allocator);
        PlanarBuffer delayed = MakeBuffer(channels, Frames, allocator);
        uint32 base = 0;
        const auto block = [&]() noexcept {
            for (uint32 channel = 0; channel < channels; ++channel) {
                for (uint32 frame = 0; frame < Frames; ++frame) {
                    ramp.View(Frames).channels[channel][frame] = static_cast<float>(base + frame);
                }
            }

            delay->Process(ramp.View(Frames), nullptr, delayed.View(Frames));
            base += Frames;
        };

        block();
        moving.delay.delayMs = 20.0f;
        delay->SetParameters(moving);
        block();
        bool linear = true;
        for (uint32 frame = 0; frame < Frames; ++frame) {
            const float n = static_cast<float>(base - Frames + frame);
            const float expected = frame < 480 ? 480.0f + static_cast<float>(frame + 1) : 960.0f;
            for (uint32 channel = 0; channel < channels; ++channel) {
                const float measured = n - delayed.View(Frames).channels[channel][frame];
                linear = linear && math::Abs(measured - expected) < 0.05f;
            }
        }

        CHECK(linear);
    }
}

// 공통(3.47.3절): 생성 뒤 SetParameters·Process는 할당하지 않는다(리버브 포함). 값 검사는
// InvalidArgument다.
TEST(Audio_AudioEffect_NoAllocationAndValidation) {
    SystemAllocator system;
    CountingAllocator allocator(system);
    PlanarBuffer input = MakeBuffer(2, MaxBlockFrames, system);
    PlanarBuffer output = MakeBuffer(2, MaxBlockFrames, system);
    RandomStream random(19);
    FillRandom(input.View(MaxBlockFrames), random);
    PlanarBuffer key = MakeBuffer(1, MaxBlockFrames, system);
    FillRandom(key.View(MaxBlockFrames), random);
    const PlanarConstView keyView = key.View(MaxBlockFrames);
    for (uint32 index = 0; index < AudioEffectKindCount; ++index) {
        const auto kind = static_cast<AudioEffectKind>(index);
        if (kind == AudioEffectKind::Convolution) {
            continue;
        }

        AudioEffectParams params = MakeAudioEffectParams(kind);
        params.eq.bandCount = MaxEqBands;
        for (EqBand& band : params.eq.bands) {
            band.enabled = true;
            band.gainDb = 3.0f;
        }

        params.dynamics.settings.keyLowShelf.enabled = true;
        UniquePtr<AudioEffect> effect = MakeEffect(params, 2, allocator);
        const uint32 before = allocator.allocations;
        params.eq.bands[0].gainDb = -3.0f;
        params.dynamics.settings.thresholdDb = -12.0f;
        params.dynamics.settings.lookaheadMs = 20.0f;
        params.delay.delayMs = 50.0f;
        params.reverb.decayTime = 3.0f;
        params.reverb.wetLevel = 0.8f;
        params.filter.circuit = FilterEffectCircuit::Ladder;
        params.chorus.depth = 1.0f;
        params.phaser.quadraturePhase = true;
        params.ringModulation.shape = OscShape::Square;
        effect->SetParameters(params);
        effect->Process(input.View(MaxBlockFrames), &keyView, output.View(MaxBlockFrames));
        effect->Reset();
        CHECK(allocator.allocations == before);
    }

    AudioEffectParams eq = EqParams(MaxEqBands + 1);
    CHECK(ValidateAudioEffectParams(eq).Error() == ErrorCode::InvalidArgument);
    eq = EqParams(1);
    eq.eq.bands[0].frequency = 10.0f;
    CHECK(ValidateAudioEffectParams(eq).Error() == ErrorCode::InvalidArgument);
    eq.eq.bands[0].frequency = 1000.0f;
    eq.eq.bands[0].bandwidth = 3.0f;
    CHECK(ValidateAudioEffectParams(eq).Error() == ErrorCode::InvalidArgument);
    AudioEffectParams dynamics = MakeAudioEffectParams(AudioEffectKind::Dynamics);
    dynamics.dynamics.settings.ratio = 0.5f;
    CHECK(ValidateAudioEffectParams(dynamics).Error() == ErrorCode::InvalidArgument);
    dynamics.dynamics.settings.ratio = 2.0f;
    dynamics.dynamics.settings.keyHighShelf.gainDb = 12.0f;
    CHECK(ValidateAudioEffectParams(dynamics).Error() == ErrorCode::InvalidArgument);
    AudioEffectParams delay = MakeAudioEffectParams(AudioEffectKind::Delay);
    delay.delay.maximumDelayMs = 5.0f;
    CHECK(ValidateAudioEffectParams(delay).Error() == ErrorCode::InvalidArgument);
    CHECK(CreateAudioEffect(delay, Rate, 2, MaxBlockFrames, system).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(CreateAudioEffect(MakeAudioEffectParams(AudioEffectKind::Eq), Rate, 0, MaxBlockFrames,
                            system)
              .Error() == ErrorCode::InvalidArgument);
}

// 리뷰 반영(3.47.4절): 끈 EQ 밴드를 다시 켜면 옛 상태 없이 새 필터로 시작한다(새로 만든 효과와
// 같다).
TEST(Audio_EqEffect_ReenableResetsBand) {
    SystemAllocator allocator;
    RandomStream random(23);
    PlanarBuffer input = MakeBuffer(2, Frames, allocator);
    PlanarBuffer output = MakeBuffer(2, Frames, allocator);
    PlanarBuffer expected = MakeBuffer(2, Frames, allocator);
    AudioEffectParams params = EqParams(1);
    params.eq.bands[0] = {true, 800.0f, 1.0f, 12.0f};
    UniquePtr<AudioEffect> eq = MakeEffect(params, 2, allocator);
    FillRandom(input.View(Frames), random);
    eq->Process(input.View(Frames), nullptr, output.View(Frames));
    params.eq.bands[0].enabled = false;
    eq->SetParameters(params);
    FillRandom(input.View(Frames), random);
    eq->Process(input.View(Frames), nullptr, output.View(Frames));
    params.eq.bands[0].enabled = true;
    eq->SetParameters(params);
    FillRandom(input.View(Frames), random);
    eq->Process(input.View(Frames), nullptr, output.View(Frames));
    UniquePtr<AudioEffect> fresh = MakeEffect(params, 2, allocator);
    fresh->Process(input.View(Frames), nullptr, expected.View(Frames));
    CHECK(BitEqual(output.View(Frames), expected.View(Frames)));
}

// key 채널이 입력보다 적으면(link Disabled) 이득 채널 i는 key 채널 i mod key다(UE).
TEST(Audio_DynamicsKey_FewerKeyChannelsWrap) {
    SystemAllocator allocator;
    DynamicsSettings settings = MakeAudioEffectParams(AudioEffectKind::Dynamics).dynamics.settings;
    settings.linkMode = DynamicsLinkMode::Disabled;
    settings.thresholdDb = -20.0f;
    settings.ratio = 4.0f;
    settings.lookaheadMs = 0.0f;
    auto made = DynamicsProcessor::TryCreate(Rate, 3, settings, allocator);
    REQUIRE(made);
    PlanarBuffer buffer = MakeBuffer(3, Frames, allocator);
    Fill(buffer.View(Frames), 0.05f);
    PlanarBuffer key = MakeBuffer(2, Frames, allocator);
    for (uint32 frame = 0; frame < Frames; ++frame) {
        key.View(Frames).channels[0][frame] = 1.0f;
        key.View(Frames).channels[1][frame] = 0.01f;
    }

    const PlanarConstView keyView = key.View(Frames);
    made.Value().Process(buffer.View(Frames), &keyView);
    const float* left = buffer.View(Frames).channels[0];
    const float* right = buffer.View(Frames).channels[1];
    const float* third = buffer.View(Frames).channels[2];
    CHECK(left[Frames - 1] < 0.025f);
    CHECK(math::Abs(right[Frames - 1] - 0.05f) < 1.0e-6f);
    bool wrapped = true;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        wrapped = wrapped && third[frame] == left[frame];
    }

    CHECK(wrapped);
}

// audition은 지연·엔벌로프를 진행하지 않아, 끈 뒤는 audition 블록이 없었던 것처럼 이어진다(UE).
TEST(Audio_DynamicsKey_AuditionPausesState) {
    SystemAllocator allocator;
    RandomStream random(29);
    DynamicsSettings settings = MakeAudioEffectParams(AudioEffectKind::Dynamics).dynamics.settings;
    settings.thresholdDb = -24.0f;
    settings.ratio = 6.0f;
    auto withAudition = DynamicsProcessor::TryCreate(Rate, 2, settings, allocator);
    auto without = DynamicsProcessor::TryCreate(Rate, 2, settings, allocator);
    REQUIRE(withAudition && without);
    PlanarBuffer first = MakeBuffer(2, Frames, allocator);
    FillRandom(first.View(Frames), random);
    PlanarBuffer firstCopy = MakeBuffer(2, Frames, allocator);
    PlanarBuffer last = MakeBuffer(2, Frames, allocator);
    FillRandom(last.View(Frames), random);
    PlanarBuffer lastCopy = MakeBuffer(2, Frames, allocator);
    PlanarBuffer middle = MakeBuffer(2, Frames, allocator);
    FillRandom(middle.View(Frames), random);
    for (uint32 channel = 0; channel < 2; ++channel) {
        for (uint32 frame = 0; frame < Frames; ++frame) {
            firstCopy.View(Frames).channels[channel][frame] =
                first.View(Frames).channels[channel][frame];
            lastCopy.View(Frames).channels[channel][frame] =
                last.View(Frames).channels[channel][frame];
        }
    }

    withAudition.Value().Process(first.View(Frames));
    DynamicsSettings audition = settings;
    audition.keyAudition = true;
    REQUIRE(withAudition.Value().SetSettings(audition));
    withAudition.Value().Process(middle.View(Frames));
    REQUIRE(withAudition.Value().SetSettings(settings));
    withAudition.Value().Process(last.View(Frames));
    without.Value().Process(firstCopy.View(Frames));
    without.Value().Process(lastCopy.View(Frames));
    CHECK(BitEqual(last.View(Frames), lastCopy.View(Frames)));
}

} // namespace audio_effect_tests_file
