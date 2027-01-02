#include "AudioTestSupport.h"

#include <Audio/AudioEffect.h>
#include <Audio/Biquad.h>
#include <Audio/MidSide.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 음색·변조 효과 일곱의 시험이다(Docs/Design/AudioSystem 3.72.4·3.72.6절): 알려진 답, UE에서 고친
// 결함, 값 범위, 블록을 나눠도 같은 출력, 비유한 입력 뒤의 회복.
using namespace rocks;
namespace sound_effect_kind_tests_file {

using namespace rocks::audio;
using namespace rocks::audio::audiotest;
using platform::PlatformMath;

namespace {

constexpr uint32 Rate = 48000;
constexpr uint32 Block = MaxBlockFrames;
constexpr double ToneHz = 1000.0;
// 포화가 결과를 바꾸지 않을 만큼 작은 입력이다.
constexpr float SmallLevel = 1.0e-3f;
constexpr AudioEffectKind NewKinds[] = {
    AudioEffectKind::Filter,         AudioEffectKind::Chorus,      AudioEffectKind::Phaser,
    AudioEffectKind::BitCrusher,     AudioEffectKind::WaveShaper,  AudioEffectKind::Foldback,
    AudioEffectKind::RingModulation, AudioEffectKind::StereoDelay, AudioEffectKind::MidSideSpreader,
    AudioEffectKind::Panner};

UniquePtr<AudioEffect> Make(const AudioEffectParams& params, uint32 channels,
                            Allocator& allocator) noexcept {
    auto created = CreateAudioEffect(params, Rate, channels, Block, allocator);
    if (!created) {
        platform::Fatal("Sound effect kind test effect was rejected");
    }

    return Move(created.Value());
}

// 효과를 frame마다 돌린다. source(frame, channel)이 입력이고 sink(frame, output)이 결과를 본다.
template <class Source, class Sink>
void Run(AudioEffect& effect, uint32 total, uint32 chunk, Allocator& allocator, Source source,
         Sink sink) noexcept {
    const uint32 channels = effect.Channels();
    PlanarBuffer input = MakeBuffer(channels, Block, allocator);
    PlanarBuffer output = MakeBuffer(channels, Block, allocator);
    for (uint32 base = 0; base < total;) {
        const uint32 frames = math::Min(chunk, total - base);
        const PlanarView in = input.View(frames);
        for (uint32 channel = 0; channel < channels; ++channel) {
            for (uint32 frame = 0; frame < frames; ++frame) {
                in.channels[channel][frame] = source(base + frame, channel);
            }
        }

        effect.Process(in, nullptr, output.View(frames));
        for (uint32 frame = 0; frame < frames; ++frame) {
            sink(base + frame, output.View(frames), frame);
        }

        base += frames;
    }
}

// 사인 입력에 대한 첫 채널의 크기 비율이다(앞 절반은 자리 잡는 시간).
double ToneGain(AudioEffect& effect, double frequency, Allocator& allocator,
                uint32 measuredChannel = 0) noexcept {
    double real = 0.0;
    double imaginary = 0.0;
    const double step = math::TwoPi<double> * frequency / Rate;
    Run(
        effect, 2 * Rate, Block, allocator,
        [&](uint32 frame, uint32) noexcept {
            return static_cast<float>(SmallLevel * PlatformMath::Sin(step * frame));
        },
        [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
            if (frame >= Rate) {
                const double value = output.channels[measuredChannel][index];
                real += value * PlatformMath::Cos(step * frame);
                imaginary += value * PlatformMath::Sin(step * frame);
            }
        });
    return 2.0 * PlatformMath::Sqrt(real * real + imaginary * imaginary) / Rate / SmallLevel;
}

AudioEffectParams FilterParams(FilterEffectCircuit circuit, FilterEffectType type,
                               float q = 1.0f) noexcept {
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Filter);
    params.filter.circuit = circuit;
    params.filter.type = type;
    params.filter.cutoffHz = static_cast<float>(ToneHz);
    params.filter.q = q;
    return params;
}

bool Within(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

} // namespace

// 차단 주파수에서 1극은 −3 dB, state variable은 Q′배다(band-stop은 0). 멀리서는 종류대로 지나거나
// 막힌다.
TEST(Audio_FilterEffect_Responses) {
    SystemAllocator allocator;
    const auto gain = [&](FilterEffectCircuit circuit, FilterEffectType type, double frequency,
                          float q) noexcept {
        UniquePtr<AudioEffect> effect = Make(FilterParams(circuit, type, q), 1, allocator);
        return ToneGain(*effect, frequency, allocator);
    };

    const double half = 1.0 / PlatformMath::Sqrt(2.0);
    for (const FilterEffectType type : {FilterEffectType::LowPass, FilterEffectType::HighPass}) {
        CHECK(Within(gain(FilterEffectCircuit::OnePole, type, ToneHz, 1.0f), half, 1.0e-3));
    }

    // Q 2 → Q′ = 0.5 + 24.5 ÷ 9다.
    const double resonance = 0.5 + 24.5 / 9.0;
    for (const FilterEffectType type :
         {FilterEffectType::LowPass, FilterEffectType::HighPass, FilterEffectType::BandPass}) {
        CHECK(Within(gain(FilterEffectCircuit::StateVariable, type, ToneHz, 2.0f), resonance,
                     1.0e-2));
    }

    CHECK(gain(FilterEffectCircuit::StateVariable, FilterEffectType::BandStop, ToneHz, 2.0f) <
          1.0e-3);
    for (const FilterEffectCircuit circuit :
         {FilterEffectCircuit::OnePole, FilterEffectCircuit::StateVariable,
          FilterEffectCircuit::Ladder}) {
        const double lowStop = gain(circuit, FilterEffectType::LowPass, 16000.0, 1.0f);
        const double highStop = gain(circuit, FilterEffectType::HighPass, 50.0, 1.0f);
        CHECK(lowStop < 0.06 && highStop < 0.06);
        // ladder의 되먹임은 통과 대역을 1 ÷ (1 + K)로 낮춘다(Q 1이면 K 0.1).
        const double pass = circuit == FilterEffectCircuit::Ladder ? 1.0 / 1.1 : 1.0;
        CHECK(Within(gain(circuit, FilterEffectType::LowPass, 50.0, 1.0f), pass, 1.0e-2));
    }

    const double ladderBand =
        gain(FilterEffectCircuit::Ladder, FilterEffectType::BandPass, ToneHz, 1.0f);
    CHECK(ladderBand > 0.5);
    CHECK(gain(FilterEffectCircuit::Ladder, FilterEffectType::BandPass, 50.0, 1.0f) < 0.05);
    CHECK(gain(FilterEffectCircuit::Ladder, FilterEffectType::BandPass, 16000.0, 1.0f) < 0.05);
}

// 회로가 못 내는 종류는 거절한다(UE는 low-pass로 낸다). 회로를 바꾸면 옛 상태가 나오지 않는다.
TEST(Audio_FilterEffect_CircuitRules) {
    SystemAllocator allocator;
    const auto supported = [](FilterEffectCircuit circuit, FilterEffectType type) noexcept {
        return ValidateAudioEffectParams(FilterParams(circuit, type)).IsOk();
    };

    CHECK(!supported(FilterEffectCircuit::OnePole, FilterEffectType::BandPass));
    CHECK(!supported(FilterEffectCircuit::OnePole, FilterEffectType::BandStop));
    CHECK(!supported(FilterEffectCircuit::Ladder, FilterEffectType::BandStop));
    CHECK(supported(FilterEffectCircuit::Ladder, FilterEffectType::BandPass));
    CHECK(supported(FilterEffectCircuit::StateVariable, FilterEffectType::BandStop));

    const AudioEffectParams ladder =
        FilterParams(FilterEffectCircuit::Ladder, FilterEffectType::LowPass);
    const AudioEffectParams variable =
        FilterParams(FilterEffectCircuit::StateVariable, FilterEffectType::LowPass);
    UniquePtr<AudioEffect> effect = Make(ladder, 1, allocator);
    const auto one = [](uint32, uint32) noexcept { return 0.5f; };
    const auto ignore = [](uint32, const PlanarView&, uint32) noexcept {};
    Run(*effect, Block, Block, allocator, one, ignore);
    effect->SetParameters(variable);
    effect->SetParameters(ladder);
    float loudest = 0.0f;
    Run(
        *effect, Block, Block, allocator, [](uint32, uint32) noexcept { return 0.0f; },
        [&](uint32, const PlanarView& output, uint32 index) noexcept {
            loudest = math::Max(loudest, math::Abs(output.channels[0][index]));
        });
    CHECK(loudest == 0.0f);
}

// 깊이 0이면 지연이 모두 5 ms다. 가운데 지연선은 두 채널을 절반씩 섞어 절반으로 낸다.
TEST(Audio_ChorusEffect_Impulse) {
    SystemAllocator allocator;
    constexpr uint32 Delay = 240;
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Chorus);
    CHECK(params.chorus.depth == 0.2f && params.chorus.spread == 0.0f);
    params.chorus.depth = 0.0f;
    for (const uint32 channels : {1u, 2u}) {
        UniquePtr<AudioEffect> effect = Make(params, channels, allocator);
        float direct[2] = {};
        float first[2] = {};
        float second[2] = {};
        float elsewhere = 0.0f;
        Run(
            *effect, 3 * Delay, Block, allocator,
            [](uint32 frame, uint32 channel) noexcept {
                return frame == 0 && channel == 0 ? 1.0f : 0.0f;
            },
            [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                for (uint32 channel = 0; channel < channels; ++channel) {
                    const float value = output.channels[channel][index];
                    if (frame == 0) {
                        direct[channel] = value;
                    } else if (frame == Delay) {
                        first[channel] = value;
                    } else if (frame == 2 * Delay) {
                        second[channel] = value;
                    } else {
                        elsewhere = math::Max(elsewhere, math::Abs(value));
                    }
                }
            });
        const double left = channels == 1 ? 0.75 : 0.625;
        CHECK(direct[0] == 0.5f && direct[1] == 0.0f);
        CHECK(Within(first[0], left, 1.0e-4) && Within(second[0], left * 0.3, 1.0e-4));
        CHECK(channels == 1 || Within(first[1], 0.125, 1.0e-4));
        CHECK(elsewhere < 1.0e-4f);
    }
}

// 깊이 1에서 왼쪽과 오른쪽 지연은 5 ms와 50 ms 사이를 반대로 오간다. spread는 왼쪽을 늦추고
// 오른쪽을 당긴다. 두 채널에 부호가 반대인 램프를 넣어 가운데를 지우고 지연을 그대로 읽는다.
TEST(Audio_ChorusEffect_SweepsDelays) {
    SystemAllocator allocator;
    for (const float spread : {0.0f, 1.0f}) {
        AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Chorus);
        params.chorus.depth = 1.0f;
        params.chorus.feedback = 0.0f;
        params.chorus.wetLevel = 1.0f;
        params.chorus.dryLevel = 0.0f;
        params.chorus.spread = spread;
        UniquePtr<AudioEffect> effect = Make(params, 2, allocator);
        // LFO 반 주기(2 Hz)의 frame 수다.
        const double shift = PlatformMath::Pow(2.0, spread * 10.0 / 12.0);
        const auto leftHalf = static_cast<uint32>(12000.0 * shift + 0.5);
        const auto rightHalf = static_cast<uint32>(12000.0 / shift + 0.5);
        double leftAtHalf = 0.0;
        double rightAtHalf = 0.0;
        double shortest = 1.0e9;
        double longest = 0.0;
        Run(
            *effect, Rate, Block, allocator,
            [](uint32 frame, uint32 channel) noexcept {
                return channel == 0 ? static_cast<float>(frame) : -static_cast<float>(frame);
            },
            [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                const double left = frame - static_cast<double>(output.channels[0][index]);
                const double right = frame + static_cast<double>(output.channels[1][index]);
                leftAtHalf = frame == leftHalf ? left : leftAtHalf;
                rightAtHalf = frame == rightHalf ? right : rightAtHalf;
                if (frame >= 2400) {
                    shortest = math::Min(shortest, math::Min(left, right));
                    longest = math::Max(longest, math::Max(left, right));
                }
            });
        CHECK(Within(leftAtHalf, 240.0, 1.0) && Within(rightAtHalf, 2400.0, 1.0));
        CHECK(Within(shortest, 240.0, 1.0) && Within(longest, 2400.0, 1.0));
    }
}

// 깊이를 바꿔도 지연이 뛰지 않는다(UE는 바로 바꿔 딱 소리가 난다).
TEST(Audio_ChorusEffect_DepthMovesSmoothly) {
    SystemAllocator allocator;
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Chorus);
    params.chorus.depth = 0.0f;
    params.chorus.frequency = 0.0f;
    params.chorus.feedback = 0.0f;
    params.chorus.wetLevel = 1.0f;
    params.chorus.dryLevel = 0.0f;
    UniquePtr<AudioEffect> effect = Make(params, 2, allocator);
    double previous = 240.0;
    double jump = 0.0;
    uint32 offset = 0;
    const auto run = [&](uint32 total) noexcept {
        Run(
            *effect, total, Block, allocator,
            [&](uint32 frame, uint32 channel) noexcept {
                const auto value = static_cast<float>(offset + frame);
                return channel == 0 ? value : -value;
            },
            [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                const double delay =
                    offset + frame - static_cast<double>(output.channels[0][index]);
                if (offset != 0) {
                    jump = math::Max(jump, math::Abs(delay - previous));
                    previous = delay;
                }
            });
        offset += total;
    };

    run(4800);
    params.chorus.depth = 1.0f;
    effect->SetParameters(params);
    run(4800);
    // 20 ms(960 frame) 동안 2160 frame을 옮긴다.
    CHECK(jump < 2.5);
    CHECK(Within(previous, 2400.0, 0.1));
}

// 젖은 소리만이면 모든 주파수가 같은 크기로 지나고, 절반을 섞으면 위상 차이만큼 줄어든다.
TEST(Audio_PhaserEffect_AllPassAndNotch) {
    SystemAllocator allocator;
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Phaser);
    params.phaser.feedback = 0.0f;
    params.phaser.wetLevel = 1.0f;
    // LFO가 멈춘다. 시작 위상(0.25)의 sine은 1이라 차단 주파수가 범위의 위쪽 끝이다.
    params.phaser.frequency = 0.0f;
    UniquePtr<AudioEffect> wet = Make(params, 1, allocator);
    CHECK(Within(ToneGain(*wet, ToneHz, allocator), 1.0, 2.0e-3));

    double real = 1.0;
    double imaginary = 0.0;
    const double omega = math::TwoPi<double> * ToneHz / Rate;
    for (const float cutoff : {1600.0f, 3300.0f, 4800.0f, 9800.0f, 16000.0f, 22000.0f}) {
        const BiquadCoefficients c = ComputeBiquad(BiquadType::AllPass, Rate, cutoff, 2.0f, 0.0f);
        const double cos1 = PlatformMath::Cos(omega);
        const double sin1 = PlatformMath::Sin(omega);
        const double cos2 = PlatformMath::Cos(2.0 * omega);
        const double sin2 = PlatformMath::Sin(2.0 * omega);
        const double upReal = c.b0 + c.b1 * cos1 + c.b2 * cos2;
        const double upImaginary = -(c.b1 * sin1 + c.b2 * sin2);
        const double downReal = 1.0 + c.a1 * cos1 + c.a2 * cos2;
        const double downImaginary = -(c.a1 * sin1 + c.a2 * sin2);
        const double scale = downReal * downReal + downImaginary * downImaginary;
        const double stageReal = (upReal * downReal + upImaginary * downImaginary) / scale;
        const double stageImaginary = (upImaginary * downReal - upReal * downImaginary) / scale;
        const double nextReal = real * stageReal - imaginary * stageImaginary;
        imaginary = real * stageImaginary + imaginary * stageReal;
        real = nextReal;
    }

    params.phaser.wetLevel = 0.5f;
    UniquePtr<AudioEffect> mixed = Make(params, 1, allocator);
    const double expected =
        0.5 * PlatformMath::Sqrt((1.0 + real) * (1.0 + real) + imaginary * imaginary);
    CHECK(expected < 0.99);
    CHECK(Within(ToneGain(*mixed, ToneHz, allocator), expected, 2.0e-3));
}

// 정의대로 계산한 값과 표본마다 같다: 256 frame마다 LFO로 차단 주파수를 옮기고, 마지막 출력을
// 되먹인다. all-pass는 회전 둘로 쓴 것이라 계수가 움직여도 에너지가 그대로다.
TEST(Audio_PhaserEffect_SweepAndFeedback) {
    SystemAllocator allocator;
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Phaser);
    params.phaser.frequency = 5.0f;
    params.phaser.feedback = 0.6f;
    params.phaser.wetLevel = 0.75f;
    UniquePtr<AudioEffect> effect = Make(params, 1, allocator);
    struct Stage {
        double low;
        double high;
        double outer = 0.0;
        double inner = 0.0;
        double z1 = 0.0;
        double z2 = 0.0;
    };

    Stage stages[] = {{16.0, 1600.0}, {33.0, 3300.0},   {48.0, 4800.0},
                      {98.0, 9800.0}, {160.0, 16000.0}, {220.0, 22000.0}};
    const auto other = [](double k) noexcept { return PlatformMath::Sqrt(1.0 - k * k); };
    double last = 0.0;
    double error = 0.0;
    const auto source = [](uint32 frame, uint32) noexcept {
        return frame % 96 < 48 ? 0.25f : -0.25f;
    };
    Run(*effect, Rate / 4, 480, allocator, source,
        [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
            if (frame % 256 == 0) {
                const double phase = 0.25 + 5.0 * frame / Rate;
                const double position = 0.5 + 0.5 * PlatformMath::Sin(math::TwoPi<double> * phase);
                for (Stage& stage : stages) {
                    const BiquadCoefficients c = ComputeBiquad(
                        BiquadType::AllPass, Rate,
                        static_cast<float>(stage.low + (stage.high - stage.low) * position), 2.0f,
                        0.0f);
                    stage.outer = c.a2;
                    stage.inner = c.a1 / (1.0 + c.a2);
                }
            }

            const double dry = source(frame, 0);
            double value = dry + 0.6 * last;
            for (Stage& stage : stages) {
                const double result = stage.outer * value + other(stage.outer) * stage.z1;
                const double middle = other(stage.outer) * value - stage.outer * stage.z1;
                stage.z1 = stage.inner * middle + other(stage.inner) * stage.z2;
                stage.z2 = other(stage.inner) * middle - stage.inner * stage.z2;
                value = result;
            }

            last = value;
            error = math::Max(error,
                              math::Abs(output.channels[0][index] - (0.75 * value + 0.25 * dry)));
        });
    CHECK(error < 1.0e-4);
}

// 입력이 끝나면 되먹임이 1이어도 소리가 커지지 않고, 1보다 작으면 사라진다(UE는 LFO가 계수를 옮길
// 때마다 에너지가 늘어 한없이 커진다).
TEST(Audio_PhaserEffect_FeedbackDoesNotGrow) {
    SystemAllocator allocator;
    for (const ControlLfoShape shape : {ControlLfoShape::Sine, ControlLfoShape::Square}) {
        for (const float frequency : {2.0f, 50.0f}) {
            for (const float feedback : {0.9f, 1.0f}) {
                AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Phaser);
                params.phaser.shape = shape;
                params.phaser.frequency = frequency;
                params.phaser.feedback = feedback;
                params.phaser.wetLevel = 1.0f;
                UniquePtr<AudioEffect> effect = Make(params, 1, allocator);
                uint32 seed = 1;
                double inputEnergy = 0.0;
                double early = 0.0;
                double late = 0.0;
                Run(
                    *effect, 5 * Rate, 480, allocator,
                    [&](uint32 frame, uint32) noexcept {
                        seed = seed * 1664525u + 1013904223u;
                        const float value = frame < Rate / 10
                                                ? static_cast<float>(seed >> 16) / 65536.0f - 0.5f
                                                : 0.0f;
                        inputEnergy += static_cast<double>(value) * value;
                        return value;
                    },
                    [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                        const double value = output.channels[0][index];
                        double& energy = frame < 2 * Rate ? early : late;
                        if (frame >= Rate && (frame < 2 * Rate || frame >= 4 * Rate)) {
                            energy += value * value;
                        }
                    });
                CHECK(inputEnergy > 100.0);
                if (feedback < 1.0f) {
                    CHECK(late < 1.0e-12);
                } else {
                    // 1초에 나오는 에너지가 3초 뒤에도 같은 크기다.
                    CHECK(early > 0.0 && late < 2.0 * early);
                }
            }
        }
    }
}

// 직교 위상을 켜면 두 채널이 달라진다.
TEST(Audio_PhaserEffect_Quadrature) {
    SystemAllocator allocator;
    for (const bool quadrature : {false, true}) {
        AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Phaser);
        params.phaser.quadraturePhase = quadrature;
        UniquePtr<AudioEffect> effect = Make(params, 2, allocator);
        bool same = true;
        Run(
            *effect, Rate / 4, Block, allocator,
            [](uint32 frame, uint32) noexcept { return frame % 48 < 24 ? 0.5f : -0.5f; },
            [&](uint32, const PlanarView& output, uint32 index) noexcept {
                same = same && output.channels[0][index] == output.channels[1][index];
            });
        CHECK(same == !quadrature);
    }
}

// 12 kHz로 낮추면 표본 하나를 네 frame 쥐고, 2 bit면 0.25 간격으로 맞춘다. 첫 표본은 바로 잡으므로
// 세 frame만 쥔다(UE).
TEST(Audio_BitCrusherEffect_HoldsAndQuantizes) {
    SystemAllocator allocator;
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::BitCrusher);
    params.bitCrusher.sampleRate = 12000.0f;
    params.bitCrusher.bitDepth = 2.0f;
    UniquePtr<AudioEffect> effect = Make(params, 2, allocator);
    const auto source = [](uint32 frame, uint32 channel) noexcept {
        const float value = static_cast<float>(frame % 64) / 64.0f;
        return channel == 0 ? value : -value;
    };
    bool exact = true;
    Run(*effect, 256, 100, allocator, source,
        [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
            for (uint32 channel = 0; channel < 2; ++channel) {
                const float held = source(frame < 3 ? 0 : (frame + 1) / 4 * 4 - 1, channel);
                const float expected =
                    0.25f * static_cast<float>(PlatformMath::Floor(held * 4.0f + 0.5f));
                exact = exact && output.channels[channel][index] == expected;
            }
        });
    CHECK(exact);
}

TEST(Audio_ShapingEffects_KnownValues) {
    SystemAllocator allocator;
    // 진폭이 두 배가 되는 dB다.
    constexpr float Double = 6.0205999f;
    const auto shape = [&](const AudioEffectParams& params, float value) noexcept {
        UniquePtr<AudioEffect> effect = Make(params, 1, allocator);
        float result = 0.0f;
        Run(
            *effect, 1, 1, allocator, [&](uint32, uint32) noexcept { return value; },
            [&](uint32, const PlanarView& output, uint32) noexcept {
                result = output.channels[0][0];
            });
        return static_cast<double>(result);
    };

    AudioEffectParams waves = MakeAudioEffectParams(AudioEffectKind::WaveShaper);
    const double half = PlatformMath::Atan(0.5) / PlatformMath::Atan(1.0);
    CHECK(Within(shape(waves, 1.0f), 1.0, 1.0e-6) && Within(shape(waves, 0.5f), half, 1.0e-6));
    // 1보다 작은 양은 1이다.
    waves.waveShaper.amount = 0.25f;
    waves.waveShaper.outputGainDb = Double;
    CHECK(Within(shape(waves, -0.5f), -2.0 * half, 1.0e-5));
    waves.waveShaper.amount = 10.0f;
    CHECK(Within(shape(waves, 0.5f), 2.0 * PlatformMath::Atan(5.0) / PlatformMath::Atan(10.0),
                 1.0e-5));

    AudioEffectParams fold = MakeAudioEffectParams(AudioEffectKind::Foldback);
    fold.foldback.thresholdDb = -Double;
    fold.foldback.outputGainDb = 0.0f;
    struct Case {
        float input;
        double expected;
    };

    for (const Case& entry : {Case{0.25f, 0.25}, Case{0.75f, 0.25}, Case{-0.75f, -0.25},
                              Case{1.0f, 0.0}, Case{1.5f, -0.5}, Case{2.5f, 0.5}}) {
        CHECK(Within(shape(fold, entry.input), entry.expected, 1.0e-5));
    }

    fold.foldback.inputGainDb = Double;
    fold.foldback.outputGainDb = Double;
    CHECK(Within(shape(fold, 0.375f), 0.5, 1.0e-5));
}

// stereo에서도 오실레이터는 정한 주파수로 돌고 크기는 ±1이다(UE는 채널마다 진행해 두 배로 돌고,
// triangle은 크기가 두 배다).
TEST(Audio_RingModulationEffect_Frequency) {
    SystemAllocator allocator;
    for (const uint32 channels : {1u, 2u}) {
        for (const OscShape shape : {OscShape::Sine, OscShape::Triangle}) {
            AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::RingModulation);
            params.ringModulation.shape = shape;
            params.ringModulation.dryLevel = 0.25f;
            UniquePtr<AudioEffect> effect = Make(params, channels, allocator);
            double error = 0.0;
            Run(
                *effect, Rate / 10, Block, allocator,
                [](uint32, uint32 channel) noexcept { return channel == 0 ? 1.0f : -1.0f; },
                [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                    const double phase = static_cast<double>(frame % 480) / 480.0;
                    const double wave = shape == OscShape::Sine
                                            ? PlatformMath::Sin(math::TwoPi<double> * phase)
                                            : (phase < 0.25 ? 4.0 * phase
                                                            : (phase < 0.75 ? 2.0 - 4.0 * phase
                                                                            : 4.0 * phase - 4.0));
                    for (uint32 channel = 0; channel < channels; ++channel) {
                        const double sign = channel == 0 ? 1.0 : -1.0;
                        error = math::Max(error, math::Abs(output.channels[channel][index] -
                                                           sign * (0.25 + 0.5 * wave)));
                    }
                });
            // sine은 근사식이라 0.0017까지 다르다.
            CHECK(error < 1.0e-3);
        }
    }
}

// saw는 UE FOsc처럼 ±1까지 오르고, square는 반 주기마다 부호가 바뀐다.
TEST(Audio_RingModulationEffect_SawAndSquare) {
    SystemAllocator allocator;
    for (const OscShape shape : {OscShape::Saw, OscShape::Square}) {
        AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::RingModulation);
        params.ringModulation.shape = shape;
        params.ringModulation.depth = 1.0f;
        UniquePtr<AudioEffect> effect = Make(params, 1, allocator);
        const auto tanh = [](double x) noexcept {
            return x * (27.0 + x * x) / (27.0 + 9.0 * x * x);
        };
        double error = 0.0;
        Run(
            *effect, Rate / 10, Block, allocator, [](uint32, uint32) noexcept { return 1.0f; },
            [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                const uint32 step = frame % 480;
                // 꺾이는 자리 둘레는 PolyBLEP가 다듬으므로 뺀다.
                if (step < 3 || step > 477 || (step > 237 && step < 243)) {
                    return;
                }

                const double expected = shape == OscShape::Saw
                                            ? tanh(1.5 * (2.0 * step / 480.0 - 1.0)) / tanh(1.5)
                                            : (step < 240 ? -1.0 : 1.0);
                error = math::Max(error, math::Abs(output.channels[0][index] - expected));
            });
        CHECK(error < 1.0e-5);
    }
}

// 1 Hz로 낮춘 bit crusher도 비유한 표본을 쥐지 않고, 쥐는 길이를 꼬리 길이로 알린다.
TEST(Audio_BitCrusherEffect_SlowHold) {
    SystemAllocator allocator;
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::BitCrusher);
    params.bitCrusher.sampleRate = 1.0f;
    UniquePtr<AudioEffect> effect = Make(params, 1, allocator);
    CHECK(effect->TailHoldFrames() >= Rate);
    bool finite = true;
    Run(
        *effect, 1000, 480, allocator,
        [](uint32, uint32) noexcept { return PlatformMath::QuietNaN<float>(); },
        [&](uint32, const PlanarView& output, uint32 index) noexcept {
            finite = finite && math::IsFinite(output.channels[0][index]);
        });
    CHECK(finite);
}

// 다른 rate에서도 만들어지고, 8채널까지 유한한 소리를 낸다. chorus는 지연이 rate에 맞고, 짝수
// 채널은 왼쪽, 홀수 채널은 오른쪽 LFO를 쓴다.
TEST(Audio_SoundEffectKinds_RatesAndChannels) {
    SystemAllocator allocator;
    for (const uint32 rate : {8000u, 44100u, 192000u}) {
        for (const AudioEffectKind kind : NewKinds) {
            AudioEffectParams params = MakeAudioEffectParams(kind);
            params.chorus.depth = 0.0f;
            params.chorus.feedback = 0.0f;
            params.chorus.dryLevel = 0.0f;
            params.chorus.wetLevel = 1.0f;
            params.filter.cutoffHz = 1.0e6f;
            auto created = CreateAudioEffect(params, rate, 8, Block, allocator);
            REQUIRE(created);
            bool finite = true;
            uint32 first = ~0u;
            double peak[2] = {};
            Run(
                *created.Value(), 4096, 480, allocator,
                [](uint32 frame, uint32 channel) noexcept {
                    return frame == 0 && channel == 3 ? 0.5f : 0.0f;
                },
                [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                    for (uint32 channel = 0; channel < 8; ++channel) {
                        finite = finite && math::IsFinite(output.channels[channel][index]);
                    }

                    const double own = math::Abs(output.channels[3][index]);
                    peak[0] = math::Max<double>(peak[0], math::Abs(output.channels[2][index]));
                    peak[1] = math::Max(peak[1], own);
                    if (own > 1.0e-6 && first == ~0u) {
                        first = frame;
                    }
                });
            CHECK(finite);
            if (kind == AudioEffectKind::Chorus) {
                // 깊이 0의 지연은 5 ms다. 다른 채널에는 가운데(8채널 평균의 절반)만 간다.
                CHECK(first == rate / 200);
                CHECK(rate % 200 != 0 || (Within(peak[0], 0.5 * 0.5 / 8.0, 1.0e-6) &&
                                          Within(peak[1], 0.5 + 0.5 * 0.5 / 8.0, 1.0e-6)));
            }
        }
    }

    AudioEffectParams spread = MakeAudioEffectParams(AudioEffectKind::Chorus);
    spread.chorus.spread = 1.0f;
    UniquePtr<AudioEffect> effect = Make(spread, 6, allocator);
    bool left = true;
    bool right = true;
    bool differs = false;
    Run(
        *effect, Rate / 2, 480, allocator,
        [](uint32 frame, uint32) noexcept { return frame % 48 < 24 ? 0.5f : -0.5f; },
        [&](uint32, const PlanarView& output, uint32 index) noexcept {
            left = left && output.channels[0][index] == output.channels[2][index] &&
                   output.channels[0][index] == output.channels[4][index];
            right = right && output.channels[1][index] == output.channels[3][index];
            differs = differs || output.channels[0][index] != output.channels[1][index];
        });
    CHECK(left && right && differs);
}

// 첫 frame에 왼쪽 1, 오른쪽 0.5를 넣으면 mode마다 정한 자리에 메아리가 난다.
TEST(Audio_StereoDelayEffect_Modes) {
    SystemAllocator allocator;
    // 왼쪽 줄 150 frame, 오른쪽 줄 50 frame이다.
    constexpr uint32 Left = 150;
    constexpr uint32 Right = 50;
    struct Case {
        StereoDelayMode mode;
        // 왼쪽 줄의 첫·둘째 메아리, 오른쪽 줄의 첫·둘째 메아리다.
        float left[2];
        uint32 leftAt[2];
        float right[2];
        uint32 rightAt[2];
    };

    const Case cases[] = {
        {StereoDelayMode::Normal,
         {1.0f, 0.5f},
         {Left, 2 * Left},
         {0.5f, 0.25f},
         {Right, 2 * Right}},
        {StereoDelayMode::Cross, {0.5f, 0.25f}, {Left, 2 * Left}, {1.0f, 0.5f}, {Right, 2 * Right}},
        {StereoDelayMode::PingPong,
         {0.5f, 0.5f},
         {Left, Left + Right},
         {1.0f, 0.25f},
         {Right, Left + Right}}};
    for (const Case& entry : cases) {
        AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::StereoDelay);
        params.stereoDelay.mode = entry.mode;
        params.stereoDelay.delayMs = 100.0f * 1000.0f / Rate;
        params.stereoDelay.delayRatio = 0.5f;
        params.stereoDelay.feedback = 0.5f;
        params.stereoDelay.wetLevel = 1.0f;
        params.stereoDelay.dryLevel = 0.25f;
        UniquePtr<AudioEffect> effect = Make(params, 3, allocator);
        CHECK(effect->TailHoldFrames() >= Left && effect->TailHoldFrames() <= Left + 2);
        float heard[3][400] = {};
        Run(
            *effect, 400, 37, allocator,
            [](uint32 frame, uint32 channel) noexcept {
                return frame != 0 ? 0.0f : (channel == 0 ? 1.0f : 0.5f);
            },
            [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                for (uint32 channel = 0; channel < 3; ++channel) {
                    heard[channel][frame] = output.channels[channel][index];
                }
            });
        CHECK(Within(heard[0][0], 0.25, 1.0e-6) && Within(heard[1][0], 0.125, 1.0e-6));
        for (uint32 echo = 0; echo < 2; ++echo) {
            CHECK(Within(heard[0][entry.leftAt[echo]], entry.left[echo], 1.0e-3));
            CHECK(Within(heard[1][entry.rightAt[echo]], entry.right[echo], 1.0e-3));
        }

        // 셋째 채널은 그대로 지나간다.
        CHECK(heard[2][0] == 0.5f && heard[2][Left] == 0.0f);
    }
}

// mono는 mode와 상관없이 단순 delay이고, 지연 0의 되먹임은 지연선의 옛 소리를 꺼내지 않는다(UE는 네
// 초 전 소리를 꺼낸다).
TEST(Audio_StereoDelayEffect_MonoAndZeroDelay) {
    SystemAllocator allocator;
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::StereoDelay);
    params.stereoDelay.delayMs = 0.0f;
    params.stereoDelay.feedback = 0.5f;
    params.stereoDelay.wetLevel = 1.0f;
    params.stereoDelay.dryLevel = 0.0f;
    UniquePtr<AudioEffect> effect = Make(params, 1, allocator);
    double late = 0.0;
    double second = 0.0;
    Run(
        *effect, 5 * Rate, Block, allocator,
        [](uint32 frame, uint32) noexcept { return frame == 0 ? 1.0f : 0.0f; },
        [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
            const double value = output.channels[0][index];
            second = frame == 1 ? value : second;
            late = frame > 1000 ? math::Max(late, math::Abs(value)) : late;
        });
    CHECK(Within(second, 0.5, 1.0e-6));
    CHECK(late < 1.0e-9);
}

// 공명이 큰 필터로 되먹여도 메아리가 커지지 않는다(UE는 한 바퀴의 이득이 1을 넘는다).
TEST(Audio_StereoDelayEffect_ResonantFeedbackIsStable) {
    SystemAllocator allocator;
    for (const StereoDelayFilterType type :
         {StereoDelayFilterType::LowPass, StereoDelayFilterType::HighPass,
          StereoDelayFilterType::BandPass, StereoDelayFilterType::Notch}) {
        for (const float cutoff : {200.0f, 2000.0f, 15000.0f}) {
            AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::StereoDelay);
            params.stereoDelay.delayMs = 5.0f;
            params.stereoDelay.feedback = 1.0f;
            params.stereoDelay.filterEnabled = true;
            params.stereoDelay.filterType = type;
            params.stereoDelay.filterCutoffHz = cutoff;
            params.stereoDelay.filterQ = 10.0f;
            params.stereoDelay.wetLevel = 1.0f;
            UniquePtr<AudioEffect> effect = Make(params, 2, allocator);
            double early = 0.0;
            double late = 0.0;
            Run(
                *effect, 6 * Rate, 480, allocator,
                [](uint32 frame, uint32) noexcept {
                    return frame < 480 ? (frame % 7 < 3 ? 0.5f : -0.5f) : 0.0f;
                },
                [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                    const double value = math::Abs(output.channels[0][index]);
                    double& peak = frame < 2 * Rate ? early : late;
                    peak = frame > Rate / 2 && (frame < 2 * Rate || frame > 5 * Rate)
                               ? math::Max(peak, value)
                               : peak;
                });
            CHECK(late <= early * 1.01 + 1.0e-6);
        }
    }
}

// 지연을 바꾸면 옛 자리와 새 자리를 섞어 옮긴다. 느린 사인에서 이웃한 표본이 뛰지 않고, 끝나면 새
// 자리에서 난다.
TEST(Audio_StereoDelayEffect_DelayChangeIsSmooth) {
    SystemAllocator allocator;
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::StereoDelay);
    params.stereoDelay.mode = StereoDelayMode::Normal;
    params.stereoDelay.delayMs = 10.0f;
    params.stereoDelay.delayRatio = 0.0f;
    params.stereoDelay.feedback = 0.0f;
    params.stereoDelay.wetLevel = 1.0f;
    params.stereoDelay.dryLevel = 0.0f;
    UniquePtr<AudioEffect> effect = Make(params, 2, allocator);
    const double step = math::TwoPi<double> * 100.0 / Rate;
    uint32 offset = 0;
    double previous = 0.0;
    double jump = 0.0;
    double error = 0.0;
    const auto run = [&](uint32 total, double delay) noexcept {
        Run(
            *effect, total, 480, allocator,
            [&](uint32 frame, uint32) noexcept {
                return static_cast<float>(PlatformMath::Sin(step * (offset + frame)));
            },
            [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                const double value = output.channels[0][index];
                jump = offset + frame > Rate / 10 ? math::Max(jump, math::Abs(value - previous))
                                                  : jump;
                previous = value;
                error =
                    frame + 480 >= total
                        ? math::Max(error, math::Abs(value - PlatformMath::Sin(
                                                                 step * (offset + frame - delay))))
                        : error;
            });
        offset += total;
    };

    run(9600, 480.0);
    params.stereoDelay.delayMs = 5.0f;
    effect->SetParameters(params);
    run(480, 480.0);
    error = 0.0;
    // 옮기는 중에 또 바꾼 값도 결국 닿는다.
    params.stereoDelay.delayMs = 2.5f;
    effect->SetParameters(params);
    run(9600, 120.0);
    CHECK(error < 1.0e-4);
    CHECK(jump < 0.02);
}

// mid-side 너비와 panner의 알려진 값이다. stereo가 아니면 그대로 지나간다.
TEST(Audio_StereoMatrixEffects_KnownValues) {
    SystemAllocator allocator;
    const auto process = [&](const AudioEffectParams& params, float left, float right, double* out,
                             uint32 channels = 2) noexcept {
        UniquePtr<AudioEffect> effect = Make(params, channels, allocator);
        Run(
            *effect, 1, 1, allocator,
            [&](uint32, uint32 channel) noexcept { return channel == 0 ? left : right; },
            [&](uint32, const PlanarView& output, uint32) noexcept {
                out[0] = output.channels[0][0];
                out[1] = channels > 1 ? output.channels[1][0] : 0.0;
            });
    };
    const auto is = [](const double* out, double left, double right) noexcept {
        return Within(out[0], left, 1.0e-6) && Within(out[1], right, 1.0e-6);
    };
    double out[2];
    AudioEffectParams spreader = MakeAudioEffectParams(AudioEffectKind::MidSideSpreader);
    process(spreader, 0.8f, 0.2f, out);
    CHECK(is(out, 0.8, 0.2));
    spreader.midSideSpreader.spread = 0.0f;
    process(spreader, 0.8f, 0.2f, out);
    CHECK(is(out, 0.5, 0.5));
    spreader.midSideSpreader.spread = 1.0f;
    process(spreader, 0.8f, 0.2f, out);
    CHECK(is(out, 0.3, -0.3));
    spreader.midSideSpreader.equalPower = true;
    process(spreader, 0.8f, 0.2f, out);
    CHECK(is(out, 0.3 * MidSideSquareRootTwo, -0.3 * MidSideSquareRootTwo));
    spreader = MakeAudioEffectParams(AudioEffectKind::MidSideSpreader);
    spreader.midSideSpreader.output = StereoChannelMode::MidSide;
    process(spreader, 0.8f, 0.2f, out);
    CHECK(is(out, 1.0, 0.6));
    spreader.midSideSpreader.input = StereoChannelMode::MidSide;
    process(spreader, 1.0f, 0.6f, out);
    CHECK(is(out, 1.0, 0.6));
    spreader.midSideSpreader.output = StereoChannelMode::LeftRight;
    process(spreader, 1.0f, 0.6f, out);
    CHECK(is(out, 0.8, 0.2));
    spreader.midSideSpreader.spread = 0.0f;
    process(spreader, 0.7f, 0.0f, out, 1);
    CHECK(is(out, 0.7, 0.0));

    const double half = PlatformMath::Sqrt(0.5);
    AudioEffectParams panner = MakeAudioEffectParams(AudioEffectKind::Panner);
    process(panner, 0.8f, 0.2f, out);
    CHECK(is(out, 0.8 * half, 0.2 * half));
    panner.panner.pan = -1.0f;
    process(panner, 0.8f, 0.2f, out);
    CHECK(is(out, 0.8, 0.0));
    panner.panner.pan = 1.0f;
    process(panner, 0.8f, 0.2f, out);
    CHECK(is(out, 0.0, 0.2));
    panner.panner.pan = 0.0f;
    panner.panner.spread = -1.0f;
    process(panner, 0.8f, 0.2f, out);
    CHECK(is(out, 0.2 * half, 0.8 * half));
    panner.panner.spread = 0.0f;
    process(panner, 0.8f, 0.2f, out);
    CHECK(is(out, 0.5, 0.5));
}

// 자리를 바꾸면 20 ms 동안 옮기고 새 값에 정확히 닿는다.
TEST(Audio_StereoMatrixEffects_MoveSmoothly) {
    SystemAllocator allocator;
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Panner);
    params.panner.pan = -1.0f;
    UniquePtr<AudioEffect> effect = Make(params, 2, allocator);
    params.panner.pan = 1.0f;
    effect->SetParameters(params);
    double previous = 1.0;
    double jump = 0.0;
    double left = 1.0;
    double right = 0.0;
    Run(
        *effect, 960, 100, allocator, [](uint32, uint32) noexcept { return 1.0f; },
        [&](uint32, const PlanarView& output, uint32 index) noexcept {
            left = output.channels[0][index];
            right = output.channels[1][index];
            jump = math::Max(jump, math::Abs(left - previous));
            previous = left;
        });
    CHECK(Within(left, 0.0, 1.0e-6) && Within(right, 1.0, 1.0e-6));
    CHECK(jump < 0.002);
}

// 블록을 어떻게 나눠도 같고, Reset은 처음으로 되돌린다.
TEST(Audio_SoundEffectKinds_ChunksAndReset) {
    SystemAllocator allocator;
    constexpr uint32 Total = 4000;
    for (const AudioEffectKind kind : NewKinds) {
        for (const uint32 channels : {1u, 2u, 6u}) {
            const AudioEffectParams params = MakeAudioEffectParams(kind);
            UniquePtr<AudioEffect> effect = Make(params, channels, allocator);
            const auto source = [](uint32 frame, uint32 channel) noexcept {
                return static_cast<float>((frame * 7919u + channel * 104729u) % 2001u) / 1000.0f -
                       1.0f;
            };
            PlanarBuffer whole = MakeBuffer(channels, Total, allocator);
            bool same = true;
            for (const uint32 chunk : {Block, 37u}) {
                effect->Reset();
                Run(*effect, Total, chunk, allocator, source,
                    [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                        for (uint32 channel = 0; channel < channels; ++channel) {
                            float& kept = whole.View(Total).channels[channel][frame];
                            const float value = output.channels[channel][index];
                            same = same && (chunk == Block || kept == value);
                            kept = value;
                        }
                    });
            }

            CHECK(same);
        }
    }
}

// 비유한 입력 뒤에도 소리가 돌아온다.
TEST(Audio_SoundEffectKinds_RecoverFromNonFinite) {
    SystemAllocator allocator;
    const float bad[] = {platform::PlatformMath::QuietNaN<float>(),
                         platform::PlatformMath::Infinity<float>()};
    for (const AudioEffectKind kind : NewKinds) {
        for (const FilterEffectCircuit circuit :
             {FilterEffectCircuit::OnePole, FilterEffectCircuit::StateVariable,
              FilterEffectCircuit::Ladder}) {
            AudioEffectParams params = MakeAudioEffectParams(kind);
            params.filter.circuit = circuit;
            UniquePtr<AudioEffect> effect = Make(params, 2, allocator);
            bool finite = true;
            Run(
                *effect, Rate, 480, allocator,
                [&](uint32 frame, uint32) noexcept {
                    return frame < 2 ? bad[frame] : 0.25f * static_cast<float>(frame % 2);
                },
                [&](uint32 frame, const PlanarView& output, uint32 index) noexcept {
                    finite =
                        finite && (frame < Rate / 2 || (math::IsFinite(output.channels[0][index]) &&
                                                        math::IsFinite(output.channels[1][index])));
                });
            CHECK(finite);
        }
    }
}

// 범위 밖 값은 InvalidArgument다(UE는 자른다). 양 끝 값은 받는다.
TEST(Audio_SoundEffectKinds_Ranges) {
    struct Range {
        AudioEffectKind kind;
        float& (*field)(AudioEffectParams&) noexcept;
        float low;
        float high;
    };

    // 상한이 없는 값은 아주 큰 값까지 받는다.
    constexpr float Open = 1.0e6f;
#define ROCKS_TEST_RANGE(kind, path, low, high)                                                    \
    Range {                                                                                        \
        AudioEffectKind::kind, [](AudioEffectParams& p) noexcept -> float& { return p.path; },     \
            low, high                                                                              \
    }
    const Range ranges[] = {
        ROCKS_TEST_RANGE(Filter, filter.cutoffHz, 20.0f, Open),
        ROCKS_TEST_RANGE(Filter, filter.q, 0.5f, 10.0f),
        ROCKS_TEST_RANGE(Chorus, chorus.depth, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(Chorus, chorus.frequency, 0.0f, Open),
        ROCKS_TEST_RANGE(Chorus, chorus.feedback, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(Chorus, chorus.wetLevel, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(Chorus, chorus.dryLevel, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(Chorus, chorus.spread, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(Phaser, phaser.wetLevel, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(Phaser, phaser.frequency, 0.0f, Open),
        ROCKS_TEST_RANGE(Phaser, phaser.feedback, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(BitCrusher, bitCrusher.sampleRate, 0.1f, 96000.0f),
        ROCKS_TEST_RANGE(BitCrusher, bitCrusher.bitDepth, 1.0f, 24.0f),
        ROCKS_TEST_RANGE(WaveShaper, waveShaper.amount, 0.0f, Open),
        ROCKS_TEST_RANGE(WaveShaper, waveShaper.outputGainDb, -60.0f, 20.0f),
        ROCKS_TEST_RANGE(Foldback, foldback.inputGainDb, 0.0f, 60.0f),
        ROCKS_TEST_RANGE(Foldback, foldback.thresholdDb, -90.0f, 0.0f),
        ROCKS_TEST_RANGE(Foldback, foldback.outputGainDb, -90.0f, 20.0f),
        ROCKS_TEST_RANGE(StereoDelay, stereoDelay.delayMs, 0.0f, 2000.0f),
        ROCKS_TEST_RANGE(StereoDelay, stereoDelay.feedback, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(StereoDelay, stereoDelay.delayRatio, -1.0f, 1.0f),
        ROCKS_TEST_RANGE(StereoDelay, stereoDelay.wetLevel, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(StereoDelay, stereoDelay.dryLevel, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(StereoDelay, stereoDelay.filterCutoffHz, 20.0f, 20000.0f),
        ROCKS_TEST_RANGE(StereoDelay, stereoDelay.filterQ, 0.5f, 10.0f),
        ROCKS_TEST_RANGE(MidSideSpreader, midSideSpreader.spread, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(Panner, panner.spread, -1.0f, 1.0f),
        ROCKS_TEST_RANGE(Panner, panner.pan, -1.0f, 1.0f),
        ROCKS_TEST_RANGE(RingModulation, ringModulation.frequency, 5.0f, Open),
        ROCKS_TEST_RANGE(RingModulation, ringModulation.depth, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(RingModulation, ringModulation.dryLevel, 0.0f, 1.0f),
        ROCKS_TEST_RANGE(RingModulation, ringModulation.wetLevel, 0.0f, 1.0f)};
#undef ROCKS_TEST_RANGE
    SystemAllocator allocator;
    for (const Range& range : ranges) {
        AudioEffectParams params = MakeAudioEffectParams(range.kind);
        const auto accepted = [&](float value) noexcept {
            range.field(params) = value;
            return ValidateAudioEffectParams(params).IsOk();
        };

        CHECK(accepted(range.low) && accepted(range.high));
        // 끝 값으로도 효과가 만들어지고 유한한 소리를 낸다.
        UniquePtr<AudioEffect> effect = Make(params, 2, allocator);
        bool finite = true;
        Run(
            *effect, 4096, Block, allocator,
            [](uint32 frame, uint32) noexcept { return frame % 32 < 16 ? 0.5f : -0.5f; },
            [&](uint32, const PlanarView& output, uint32 index) noexcept {
                finite = finite && math::IsFinite(output.channels[1][index]);
            });
        CHECK(finite);
        CHECK(!accepted(range.low - 0.05f) && !accepted(platform::PlatformMath::QuietNaN<float>()));
        CHECK(range.high == Open || !accepted(range.high + 0.5f));
    }

    AudioEffectParams shape = MakeAudioEffectParams(AudioEffectKind::Phaser);
    shape.phaser.shape = static_cast<ControlLfoShape>(7);
    CHECK(!ValidateAudioEffectParams(shape));
    shape = MakeAudioEffectParams(AudioEffectKind::RingModulation);
    shape.ringModulation.shape = static_cast<OscShape>(4);
    CHECK(!ValidateAudioEffectParams(shape));
    shape = MakeAudioEffectParams(AudioEffectKind::StereoDelay);
    shape.stereoDelay.mode = static_cast<StereoDelayMode>(3);
    CHECK(!ValidateAudioEffectParams(shape));
    shape = MakeAudioEffectParams(AudioEffectKind::StereoDelay);
    shape.stereoDelay.filterType = static_cast<StereoDelayFilterType>(4);
    CHECK(!ValidateAudioEffectParams(shape));
    shape = MakeAudioEffectParams(AudioEffectKind::MidSideSpreader);
    shape.midSideSpreader.input = static_cast<StereoChannelMode>(2);
    CHECK(!ValidateAudioEffectParams(shape));
}

} // namespace sound_effect_kind_tests_file
