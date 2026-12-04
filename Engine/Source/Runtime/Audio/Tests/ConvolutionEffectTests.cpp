#include "AudioTestSupport.h"

#include <Audio/ChannelMap.h>
#include <Audio/ConvolutionEffect.h>
#include <Audio/OfflineAudioRender.h>
#include <Audio/PartitionedConvolution.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// AU10e1 convolution 시험이다(Docs/Design/AudioSystem 3.56.2·3.56.3·3.56.7절): 시간 영역 직접
// convolution과 비교(P × B, 지연 규칙), gain 행렬(true stereo·mono→true stereo·모노 버스), IR 0
// frame, rate 변환 길이, 효과 wet·dry·normalization·bypass·ramp, 출력 처리(업믹스·side →
// back·downmix·위치 매칭), rear bleed·flip·위상 반전·보상 이득, 상한, 믹서 꼬리 규칙·재개 Reset,
// 오프라인 재현.
using namespace rocks;
namespace convolution_effect_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Rate = DefaultMixSampleRate;
constexpr uint32 Block = 256;
constexpr float Tolerance = 1.0e-5f;
// mono → stereo 업믹스 이득(UE FSimpleUpmixer)과 bleed 보상 식의 다운믹스 이득이다.
constexpr float UpmixGain = 0.707f;
constexpr float MixdownGain = 0.707f;
constexpr float SideBackGain = 0.5f;

bool Near(float actual, float expected, float tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

// planar IR 원본이다(samples가 채널 × frames를 쥐고 source가 가리킨다 — 옮기지 않는다).
struct ImpulseData {
    explicit ImpulseData(Allocator& allocator) noexcept : samples(allocator) {
    }

    float* Channel(uint32 channel) noexcept {
        return samples.Data() + static_cast<usize>(channel) * source.frameCount;
    }

    Array<float> samples;
    const float* channels[MaxClipChannels] = {};
    ImpulseSource source;
};

void Prepare(ImpulseData& data, uint32 channels, uint32 frames, uint32 rate = Rate,
             bool trueStereo = false) noexcept {
    const usize floats = static_cast<usize>(channels) * (frames == 0 ? 1 : frames);
    if (!data.samples.TryResize(floats)) {
        platform::Fatal("Convolution test impulse was not allocated");
    }

    platform::MemoryZero(data.samples.Data(), floats * sizeof(float));
    data.source.channelCount = channels;
    data.source.frameCount = frames;
    data.source.sampleRate = rate;
    data.source.trueStereo = trueStereo;
    for (uint32 channel = 0; channel < channels; ++channel) {
        data.channels[channel] = data.samples.Data() + static_cast<usize>(channel) * frames;
    }

    data.source.channels = data.channels;
}

SharedPtr<const PartitionedImpulse> Partition(const ImpulseData& data, uint32 partitionFrames,
                                              Allocator& allocator) noexcept {
    auto made = PartitionedImpulse::TryCreate(data.source, partitionFrames, Rate, allocator);
    if (!made) {
        platform::Fatal("Convolution test impulse was rejected");
    }

    return Move(made.Value());
}

ConvolutionEffectParams Values(float wet = 1.0f, float normalization = 1.0f) noexcept {
    ConvolutionEffectParams values;
    values.wetLevel = wet;
    values.normalizationGain = normalization;
    return values;
}

AudioEffectParams ParamsOf(const ConvolutionEffectParams& values) noexcept {
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Convolution);
    params.convolution = values;
    return params;
}

UniquePtr<AudioEffect> MakeEffect(SharedPtr<const PartitionedImpulse> impulse, uint32 channels,
                                  const ConvolutionEffectParams& values,
                                  const ConvolutionEffectLayout& layout,
                                  Allocator& allocator) noexcept {
    auto made = CreateConvolutionEffect(ParamsOf(values), layout, Move(impulse), Rate, channels,
                                        Block, allocator);
    if (!made) {
        platform::Fatal("Convolution test effect was rejected");
    }

    return Move(made.Value());
}

// bus 채널 drive의 frame 0에 1을 넣고 한 블록 돌린다(나머지 입력 0).
void RunImpulse(AudioEffect& effect, PlanarBuffer& input, PlanarBuffer& output, uint32 drive,
                float value = 1.0f) noexcept {
    input.Clear();
    if (drive < input.ChannelCount()) {
        input.View(Block).channels[drive][0] = value;
    }

    effect.Process(input.View(Block), nullptr, output.View(Block));
}

float At(PlanarBuffer& buffer, uint32 channel, uint32 frame) noexcept {
    return buffer.View(Block).channels[channel][frame];
}

// 출력 행렬 한 경우: O채널 IR(각 채널 delta)·버스 channels, 버스 입력 drive의 출력 frame 0이
// 기대값과 같다(mixInputToImpulse 거짓 — 버스 칸 o가 O 칸 o로 간다).
bool CheckRow(uint32 outputs, uint32 channels, uint32 drive, const float (&expected)[8],
              const ConvolutionEffectParams& values, bool mixOutput,
              Allocator& allocator) noexcept {
    ImpulseData data(allocator);
    Prepare(data, outputs, 1);
    for (uint32 channel = 0; channel < outputs; ++channel) {
        data.Channel(channel)[0] = 1.0f;
    }

    ConvolutionEffectLayout layout;
    layout.mixInputToImpulse = false;
    layout.mixOutputToOutput = mixOutput;
    UniquePtr<AudioEffect> effect =
        MakeEffect(Partition(data, Block, allocator), channels, values, layout, allocator);
    PlanarBuffer input = audiotest::MakeBuffer(channels, Block, allocator);
    PlanarBuffer output = audiotest::MakeBuffer(channels, Block, allocator);
    RunImpulse(*effect, input, output, drive);
    bool same = true;
    for (uint32 bus = 0; bus < channels; ++bus) {
        same = same && Near(At(output, bus, 0), expected[bus]);
    }

    return same;
}

AudioClipId RegisterImpulseClip(AudioMixer& mixer, const float* samples, uint32 frames) noexcept {
    AudioClipDesc desc;
    desc.channels[0] = samples;
    desc.channelCount = 1;
    desc.frameCount = frames;
    desc.sampleRate = Rate;
    auto registered = mixer.RegisterClip(desc);
    if (!registered) {
        platform::Fatal("Convolution test clip was rejected");
    }

    return registered.Value();
}

OfflineAudioRender MakeRig(Allocator& allocator) noexcept {
    AudioMixerConfig config;
    config.blockFrames = Block;
    config.layout = ChannelLayout::Stereo;
    config.masterLimiterEnabled = false;
    config.maxVoices = 4;
    config.maxClips = 2;
    config.maxEffects = 4;
    auto created = OfflineAudioRender::TryCreate(config, allocator);
    if (!created) {
        platform::Fatal("Convolution test mixer was rejected");
    }

    return Move(created.Value());
}

// 버스 하나에 convolution 효과 체인을 단 믹서다(mono 임펄스 clip을 그 버스로 재생).
struct ConvolutionRig {
    ConvolutionRig(SharedPtr<const PartitionedImpulse> impulse, Allocator& allocator) noexcept
        : rig(MakeRig(allocator)), clip(allocator) {
        AudioMixer& mixer = rig.Mixer();
        auto acquired = mixer.AcquireBus();
        auto created = CreateConvolutionEffect(ParamsOf(Values()), ConvolutionEffectLayout{},
                                               Move(impulse), Rate, 2, Block, allocator);
        if (!acquired || !created || !clip.TryResize(Block)) {
            platform::Fatal("Convolution test rig was not built");
        }

        bus = acquired.Value();
        auto effect = mixer.AcquireEffect(Move(created.Value()));
        if (!effect) {
            platform::Fatal("Convolution test effect slot was not acquired");
        }

        handle = effect.Value();
        link.bus = bus;
        link.parent = AudioMixer::MasterBus();
        link.effects.chainCount = 1;
        link.effects.chains[0].id = 1;
        link.effects.chains[0].effectCount = 1;
        link.effects.chains[0].effects[0] = handle;
        link.effects.autoDisableFrames = 2 * Block;
        platform::MemoryZero(clip.Data(), clip.Size() * sizeof(float));
        clip[0] = 1.0f;
        clipId = RegisterImpulseClip(mixer, clip.Data(), Block);
    }

    bool Publish() noexcept {
        return static_cast<bool>(rig.Mixer().PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
    }

    bool Play() noexcept {
        AudioMixer& mixer = rig.Mixer();
        auto voice = mixer.AcquireVoice();
        if (!voice) {
            return false;
        }

        AudioVoiceRoute route;
        route.sendCount = 1;
        route.sends[0].bus = bus;
        route.sends[0].level = 1.0f;
        auto play = mixer.PreparePlay(voice.Value(), clipId, 0, false, AudioVoiceParams{}, route);
        return play && rig.Submit(play.Value());
    }

    // blocks 블록을 렌더해 왼쪽 채널을 돌려준다.
    Array<float> RenderLeft(uint32 blocks, Allocator& allocator) noexcept {
        Array<float> interleaved(allocator);
        Array<float> left(allocator);
        const usize frames = static_cast<usize>(blocks) * Block;
        if (!interleaved.TryResize(frames * 2) || !left.TryResize(frames) ||
            !rig.Render(Span<float>(interleaved.Data(), interleaved.Size()), blocks)) {
            platform::Fatal("Convolution test render failed");
        }

        for (usize frame = 0; frame < frames; ++frame) {
            left[frame] = interleaved[frame * 2];
        }

        return left;
    }

    OfflineAudioRender rig;
    Array<float> clip;
    AudioClipId clipId;
    AudioBusHandle bus;
    AudioEffectHandle handle;
    AudioBusLink link;
};

} // namespace

// 직접 convolution과 비교: P 256·512·1024 × B 64·256·1024(P/B = 16, B/P = 4 포함), 짧은·긴 IR.
// 출력은 y[t] = Σ h[k]·x[t − 지연 − k]이고 지연은 P ≤ B면 0, P > B면 P − B다.
TEST(Audio_ConvolutionMatchesDirect) {
    SystemAllocator allocator;
    RandomStream random(23);
    constexpr uint32 TotalFrames = 4096;
    constexpr uint32 DrivenFrames = 2048;
    constexpr float ImpulseScale = 0.05f;
    bool matched = true;
    for (const uint32 partition : {256u, 512u, 1024u}) {
        for (const uint32 block : {64u, 256u, 1024u}) {
            for (const uint32 length : {100u, 1500u}) {
                ImpulseData data(allocator);
                Prepare(data, 1, length);
                for (uint32 frame = 0; frame < length; ++frame) {
                    data.Channel(0)[frame] = random.NextFloatInRange(-ImpulseScale, ImpulseScale);
                }

                const ConvolutionGainEntry entry{0, 0, 0};
                auto made = PartitionedConvolution::TryCreate(
                    Partition(data, partition, allocator), 1, 1,
                    Span<const ConvolutionGainEntry>(&entry, 1), block, allocator);
                REQUIRE(made);
                PartitionedConvolution& convolution = made.Value();
                const uint32 latency = partition > block ? partition - block : 0;
                CHECK(convolution.LatencyFrames() == latency);
                Array<float> input(allocator);
                Array<float> output(allocator);
                REQUIRE(input.TryResize(TotalFrames));
                REQUIRE(output.TryResize(TotalFrames));
                for (uint32 frame = 0; frame < TotalFrames; ++frame) {
                    input[frame] =
                        frame < DrivenFrames ? random.NextFloatInRange(-1.0f, 1.0f) : 0.0f;
                }

                for (uint32 start = 0; start < TotalFrames; start += block) {
                    const float* in = input.Data() + start;
                    float* out = output.Data() + start;
                    convolution.Process(&in, &out, block);
                }

                double worst = 0.0;
                for (uint32 frame = 0; frame < TotalFrames; ++frame) {
                    double expected = 0.0;
                    for (uint32 tap = 0; tap < length; ++tap) {
                        const int64 source = static_cast<int64>(frame) - latency - tap;
                        if (source >= 0) {
                            expected += static_cast<double>(data.Channel(0)[tap]) *
                                        static_cast<double>(input[static_cast<usize>(source)]);
                        }
                    }

                    worst = math::Max(worst, math::Abs(expected - output[frame]));
                }

                matched = matched && worst < 1.0e-4;
            }
        }
    }

    CHECK(matched);
}

// gain 행렬: true stereo(4채널 IR — 쌍 (0, p, p)·(1, n + p, p)), mono→true stereo(모노 버스에서도
// 두 출력 — UE는 오른쪽 0, 07장).
TEST(Audio_ConvolutionGainMatrix) {
    SystemAllocator allocator;
    constexpr float Gains[] = {1.0f, 0.25f, 0.5f, 0.125f};
    ImpulseData quad(allocator);
    Prepare(quad, 4, 1, Rate, true);
    for (uint32 channel = 0; channel < 4; ++channel) {
        quad.Channel(channel)[0] = Gains[channel];
    }

    UniquePtr<AudioEffect> effect = MakeEffect(Partition(quad, Block, allocator), 2, Values(),
                                               ConvolutionEffectLayout{}, allocator);
    PlanarBuffer input = audiotest::MakeBuffer(2, Block, allocator);
    PlanarBuffer output = audiotest::MakeBuffer(2, Block, allocator);
    RunImpulse(*effect, input, output, 0);
    CHECK(Near(At(output, 0, 0), Gains[0]));
    CHECK(Near(At(output, 1, 0), Gains[1]));
    RunImpulse(*effect, input, output, 1);
    CHECK(Near(At(output, 0, 0), Gains[2]));
    CHECK(Near(At(output, 1, 0), Gains[3]));

    // mono→true stereo IR(L delta 0, R delta 10) + 모노 버스: 두 출력이 2D 맵으로 내려간다.
    constexpr uint32 RightDelay = 10;
    ImpulseData pair(allocator);
    Prepare(pair, 2, RightDelay + 1, Rate, true);
    pair.Channel(0)[0] = 1.0f;
    pair.Channel(1)[RightDelay] = 1.0f;
    ChannelMapMatrix map;
    REQUIRE(Make2DChannelMap(2, ChannelLayout::Mono, false, map));
    UniquePtr<AudioEffect> mono = MakeEffect(Partition(pair, Block, allocator), 1, Values(),
                                             ConvolutionEffectLayout{}, allocator);
    PlanarBuffer monoInput = audiotest::MakeBuffer(1, Block, allocator);
    PlanarBuffer monoOutput = audiotest::MakeBuffer(1, Block, allocator);
    RunImpulse(*mono, monoInput, monoOutput, 0);
    CHECK(Near(At(monoOutput, 0, 0), map.gains[0][0]));
    CHECK(Near(At(monoOutput, 0, RightDelay), map.gains[1][0]));
    CHECK(At(monoOutput, 0, RightDelay) != 0.0f);
    auto described = DescribeConvolution(ConvolutionEffectLayout{}, nullptr, 2, Block);
    REQUIRE(described);
    CHECK(described.Value().inputChannels == 0);
}

// IR 0 frame은 분할 0개이고 출력이 무음이다. rate 변환 길이는 ⌊(L − 1)·mix / IR⌋ + 1이고 값은 선형
// 보간이다(선형 IR이면 정확히 선형).
TEST(Audio_ConvolutionEmptyAndResampled) {
    SystemAllocator allocator;
    ImpulseData empty(allocator);
    Prepare(empty, 2, 0);
    SharedPtr<const PartitionedImpulse> none = Partition(empty, Block, allocator);
    CHECK(none->PartitionCount() == 0);
    UniquePtr<AudioEffect> silent =
        MakeEffect(none, 2, Values(), ConvolutionEffectLayout{}, allocator);
    PlanarBuffer input = audiotest::MakeBuffer(2, Block, allocator);
    PlanarBuffer output = audiotest::MakeBuffer(2, Block, allocator);
    RunImpulse(*silent, input, output, 0);
    CHECK(At(output, 0, 0) == 0.0f && At(output, 1, 0) == 0.0f);

    constexpr uint32 SourceRate = 44100;
    constexpr uint32 SourceFrames = 2000;
    CHECK(ResampledImpulseFrames(44100, SourceRate, Rate) == 47999);
    CHECK(ResampledImpulseFrames(SourceFrames, SourceRate, Rate) == 2176);
    CHECK(ResampledImpulseFrames(1, SourceRate, Rate) == 1);
    CHECK(ResampledImpulseFrames(0, SourceRate, Rate) == 0);
    ImpulseData ramp(allocator);
    Prepare(ramp, 1, SourceFrames, SourceRate);
    constexpr float RampStep = 1.0e-4f;
    for (uint32 frame = 0; frame < SourceFrames; ++frame) {
        ramp.Channel(0)[frame] = RampStep * static_cast<float>(frame);
    }

    auto resampled = PartitionedImpulse::TryCreate(ramp.source, Block, Rate, allocator);
    REQUIRE(resampled);
    CHECK(resampled.Value()->FrameCount() == 2176);
    const ConvolutionGainEntry entry{0, 0, 0};
    auto made = PartitionedConvolution::TryCreate(
        resampled.Value(), 1, 1, Span<const ConvolutionGainEntry>(&entry, 1), Block, allocator);
    REQUIRE(made);
    Array<float> in(allocator);
    Array<float> out(allocator);
    REQUIRE(in.TryResize(Block));
    REQUIRE(out.TryResize(Block));
    platform::MemoryZero(in.Data(), Block * sizeof(float));
    in[0] = 1.0f;
    const float* inputs = in.Data();
    float* outputs = out.Data();
    made.Value().Process(&inputs, &outputs, Block);
    bool linear = true;
    for (uint32 frame = 0; frame < Block; ++frame) {
        const float expected = RampStep * static_cast<float>(frame) * SourceRate / Rate;
        linear = linear && Near(out[frame], expected, 1.0e-5f);
    }

    CHECK(linear);
}

// 효과 값: wet × normalization이 convolution 출력에 걸리고, dry는 DryLevel(1e−4 이하 0)이다.
// bypass는 출력 0·DryLevel 1이고, 풀면 상태를 지워 옛 꼬리를 내지 않는다. wet 변화는 한 블록
// ramp다.
TEST(Audio_ConvolutionLevelsAndBypass) {
    SystemAllocator allocator;
    constexpr uint32 EchoFrame = 300;
    ImpulseData data(allocator);
    Prepare(data, 2, EchoFrame + 1);
    data.Channel(0)[0] = 1.0f;
    data.Channel(1)[0] = 1.0f;
    data.Channel(0)[EchoFrame] = 1.0f;
    data.Channel(1)[EchoFrame] = 1.0f;
    ConvolutionEffectParams values = Values(0.5f, 0.25f);
    values.dryLevel = 0.3f;
    UniquePtr<AudioEffect> effect = MakeEffect(Partition(data, Block, allocator), 2, values,
                                               ConvolutionEffectLayout{}, allocator);
    CHECK(effect->Kind() == AudioEffectKind::Convolution);
    CHECK(effect->TailFrames() == EchoFrame + 1);
    CHECK(Near(effect->DryLevel(), 0.3f));
    PlanarBuffer input = audiotest::MakeBuffer(2, Block, allocator);
    PlanarBuffer output = audiotest::MakeBuffer(2, Block, allocator);
    RunImpulse(*effect, input, output, 0);
    CHECK(Near(At(output, 0, 0), 0.125f));
    CHECK(At(output, 1, 0) == 0.0f);

    // bypass: 출력 0, DryLevel 1. 풀면 echo(300 = 다음 블록 44)가 나지 않는다.
    values.bypass = true;
    effect->SetParameters(ParamsOf(values));
    CHECK(effect->DryLevel() == 1.0f);
    RunImpulse(*effect, input, output, MaxOutputChannels);
    CHECK(At(output, 0, EchoFrame - Block) == 0.0f);
    values.bypass = false;
    effect->SetParameters(ParamsOf(values));
    RunImpulse(*effect, input, output, MaxOutputChannels);
    bool quiet = true;
    for (uint32 frame = 0; frame < Block; ++frame) {
        quiet = quiet && At(output, 0, frame) == 0.0f;
    }

    CHECK(quiet);

    // dry 하한과 wet ramp(1 → 0: frame f는 1 − f/B배).
    values.dryLevel = 5.0e-5f;
    values.wetLevel = 1.0f;
    values.normalizationGain = 1.0f;
    effect->SetParameters(ParamsOf(values));
    CHECK(effect->DryLevel() == 0.0f);
    effect->Reset();
    input.Clear();
    audiotest::Fill(input.View(Block), 0.0f);
    PlanarView view = input.View(Block);
    for (uint32 frame = 0; frame < Block; ++frame) {
        view.channels[0][frame] = frame == 0 ? 1.0f : 0.0f;
    }

    values.wetLevel = 0.0f;
    effect->SetParameters(ParamsOf(values));
    effect->Process(input.View(Block), nullptr, output.View(Block));
    CHECK(Near(At(output, 0, 0), 1.0f));
    // 같은 블록 안 echo는 없다(300은 다음 블록) — ramp는 다음 값(0)으로 끝난다.
    RunImpulse(*effect, input, output, MaxOutputChannels);
    CHECK(At(output, 0, EchoFrame - Block) == 0.0f);
}

// 출력 처리: mono O → stereo 0.707·0.707, quad·5.1 O → 7.1의 side → side·back 0.5·0.5, quad → 5.1
// side 1, downmix는 2D 맵, 위치 매칭(섞지 않음)은 버스에 없는 위치를 버린다.
TEST(Audio_ConvolutionOutputMatrix) {
    SystemAllocator allocator;
    const ConvolutionEffectParams values = Values();
    CHECK(CheckRow(1, 2, 0, {UpmixGain, UpmixGain}, values, true, allocator));
    CHECK(CheckRow(1, 6, 0, {UpmixGain, UpmixGain}, values, true, allocator));
    CHECK(
        CheckRow(4, 8, 2, {0, 0, 0, 0, SideBackGain, 0, SideBackGain, 0}, values, true, allocator));
    CHECK(
        CheckRow(6, 8, 5, {0, 0, 0, 0, 0, SideBackGain, 0, SideBackGain}, values, true, allocator));
    CHECK(CheckRow(6, 8, 0, {1.0f}, values, true, allocator));
    CHECK(CheckRow(4, 6, 2, {0, 0, 0, 0, 1.0f, 0}, values, true, allocator));
    CHECK(CheckRow(2, 2, 1, {0, 1.0f}, values, true, allocator));
    // 위치 매칭: mono(FC)는 stereo에 없어 무음, stereo → 5.1은 FL·FR만(bleed 없음).
    ConvolutionEffectParams bleeding = values;
    bleeding.rearBleed = 0.5f;
    CHECK(CheckRow(1, 2, 0, {0, 0}, values, false, allocator));
    CHECK(CheckRow(2, 6, 0, {1.0f}, bleeding, false, allocator));
    // downmix: 6 → stereo는 2D 맵(FC → FL·FR).
    ChannelMapMatrix map;
    REQUIRE(Make2DChannelMap(6, ChannelLayout::Stereo, false, map));
    ImpulseData data(allocator);
    Prepare(data, 6, 1);
    for (uint32 channel = 0; channel < 6; ++channel) {
        data.Channel(channel)[0] = 1.0f;
    }

    UniquePtr<AudioEffect> down = MakeEffect(Partition(data, Block, allocator), 2, values,
                                             ConvolutionEffectLayout{}, allocator);
    PlanarBuffer input = audiotest::MakeBuffer(2, Block, allocator);
    PlanarBuffer output = audiotest::MakeBuffer(2, Block, allocator);
    // 버스 L → A(6) 2D 맵 → O 6 → stereo 2D 맵.
    ChannelMapMatrix up;
    REQUIRE(Make2DChannelMap(2, ChannelLayout::Surround51, false, up));
    float expectedLeft = 0.0f;
    float expectedRight = 0.0f;
    for (uint32 channel = 0; channel < 6; ++channel) {
        expectedLeft += up.gains[0][channel] * map.gains[channel][0];
        expectedRight += up.gains[0][channel] * map.gains[channel][1];
    }

    RunImpulse(*down, input, output, 0);
    CHECK(Near(At(output, 0, 0), expectedLeft));
    CHECK(Near(At(output, 1, 0), expectedRight));

    // 모든 O × 버스 조합: 방식이 수 비교와 맞고 출력이 유한하다.
    bool finite = true;
    bool modes = true;
    for (const uint32 outputs : {1u, 2u, 4u, 6u, 8u}) {
        for (const uint32 channels : {1u, 2u, 4u, 6u, 8u}) {
            ImpulseData sweep(allocator);
            Prepare(sweep, outputs, 1);
            for (uint32 channel = 0; channel < outputs; ++channel) {
                sweep.Channel(channel)[0] = 1.0f;
            }

            SharedPtr<const PartitionedImpulse> impulse = Partition(sweep, Block, allocator);
            auto described =
                DescribeConvolution(ConvolutionEffectLayout{}, impulse.Get(), channels, Block);
            REQUIRE(described);
            const ConvolutionOutputMode expected =
                outputs == channels  ? ConvolutionOutputMode::Direct
                : outputs > channels ? ConvolutionOutputMode::Downmix
                                     : ConvolutionOutputMode::Upmix;
            modes = modes && described.Value().outputMode == expected;
            UniquePtr<AudioEffect> effect =
                MakeEffect(impulse, channels, values, ConvolutionEffectLayout{}, allocator);
            PlanarBuffer in = audiotest::MakeBuffer(channels, Block, allocator);
            PlanarBuffer out = audiotest::MakeBuffer(channels, Block, allocator);
            RunImpulse(*effect, in, out, 0);
            float energy = 0.0f;
            for (uint32 channel = 0; channel < channels; ++channel) {
                const float value = At(out, channel, 0);
                finite = finite && math::IsFinite(value);
                energy += math::Abs(value);
            }

            finite = finite && energy > 0.0f;
        }
    }

    CHECK(modes);
    CHECK(finite);
}

// rear bleed(업믹스): stereo O → 5.1은 FL → SL bleed, flip이면 SR, 음수면 위상 반전. 보상 이득은
// flip이 아니면 1 / max(1, 1 + 0.707·a), flip이면 1 / √(1 + (0.707·a)²), a = Σ|bleed| / 2(UE 결함
// 수정 — 07장). 7.1은 BL·SL 둘, quad는 SL이다.
TEST(Audio_ConvolutionRearBleed) {
    SystemAllocator allocator;
    constexpr float Bleed = 0.5f;
    ConvolutionEffectParams values = Values();
    values.rearBleed = Bleed;
    const float pairAverage = 2.0f * Bleed / 2.0f;
    const float gain = 1.0f / (1.0f + MixdownGain * pairAverage);
    CHECK(CheckRow(2, 6, 0, {gain, 0, 0, 0, Bleed * gain, 0}, values, true, allocator));
    CHECK(CheckRow(2, 6, 1, {0, gain, 0, 0, 0, Bleed * gain}, values, true, allocator));
    CHECK(CheckRow(2, 4, 0, {gain, 0, Bleed * gain, 0}, values, true, allocator));
    ConvolutionEffectParams flipped = values;
    flipped.rearFlip = true;
    const float scaled = MixdownGain * pairAverage;
    const float flipGain = 1.0f / math::Sqrt(1.0f + scaled * scaled);
    CHECK(CheckRow(2, 6, 0, {flipGain, 0, 0, 0, 0, Bleed * flipGain}, flipped, true, allocator));
    ConvolutionEffectParams inverted = values;
    inverted.rearBleed = -Bleed;
    CHECK(CheckRow(2, 6, 0, {gain, 0, 0, 0, -Bleed * gain, 0}, inverted, true, allocator));
    // 7.1: FL → BL·SL(쌍 넷, a = 4·0.5/2 = 1).
    const float surroundGain = 1.0f / (1.0f + MixdownGain * (4.0f * Bleed / 2.0f));
    CHECK(CheckRow(2, 8, 0,
                   {surroundGain, 0, 0, 0, Bleed * surroundGain, 0, Bleed * surroundGain, 0},
                   values, true, allocator));
    // mono O(FC)는 bleed 대상이 없어 보상도 없다.
    CHECK(CheckRow(1, 6, 0, {UpmixGain, UpmixGain}, values, true, allocator));
}

// 생성 규칙: 상한(20 s × rate 초과) CapacityExceeded, CreateAudioEffect(Convolution)·분할 크기·rate
// 불일치·블록 2의 거듭제곱 아님·규칙 밖 true stereo InvalidArgument, 믹서는 블록과 다른 MaxFrames를
// 받지 않는다. TailFrames는 IR + 지연이다.
TEST(Audio_ConvolutionCreationRules) {
    SystemAllocator allocator;
    ImpulseData longer(allocator);
    Prepare(longer, 1, MaxImpulseResponseSeconds * Rate + 1);
    CHECK(PartitionedImpulse::TryCreate(longer.source, Block, Rate, allocator).Error() ==
          ErrorCode::CapacityExceeded);
    ImpulseData limit(allocator);
    Prepare(limit, 1, MaxImpulseResponseSeconds * Rate);
    CHECK(PartitionedImpulse::TryCreate(limit.source, Block, Rate, allocator));

    ImpulseData data(allocator);
    Prepare(data, 2, 10);
    CHECK(PartitionedImpulse::TryCreate(data.source, 128, Rate, allocator).Error() ==
          ErrorCode::InvalidArgument);
    ImpulseData odd(allocator);
    Prepare(odd, 6, 10, Rate, true);
    CHECK(PartitionedImpulse::TryCreate(odd.source, Block, Rate, allocator).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(CreateAudioEffect(ParamsOf(Values()), Rate, 2, Block, allocator).Error() ==
          ErrorCode::InvalidArgument);
    SharedPtr<const PartitionedImpulse> impulse = Partition(data, 512, allocator);
    ConvolutionEffectLayout layout;
    CHECK(CreateConvolutionEffect(ParamsOf(Values()), layout, impulse, Rate, 2, Block, allocator)
              .Error() == ErrorCode::InvalidArgument);
    layout.partitionFrames = 512;
    CHECK(CreateConvolutionEffect(ParamsOf(Values()), layout, impulse, 44100, 2, Block, allocator)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(CreateConvolutionEffect(ParamsOf(Values()), layout, impulse, Rate, 2, 200, allocator)
              .Error() == ErrorCode::InvalidArgument);
    ConvolutionEffectParams loud = Values();
    loud.normalizationGain = 6.0f;
    CHECK(CreateConvolutionEffect(ParamsOf(loud), layout, impulse, Rate, 2, Block, allocator)
              .Error() == ErrorCode::InvalidArgument);
    auto made =
        CreateConvolutionEffect(ParamsOf(Values()), layout, impulse, Rate, 2, Block, allocator);
    REQUIRE(made);
    // P 512 > B 256: 지연 256.
    CHECK(made.Value()->TailFrames() == 10 + 256);
    auto wide =
        CreateConvolutionEffect(ParamsOf(Values()), layout, impulse, Rate, 2, 512, allocator);
    REQUIRE(wide);
    OfflineAudioRender rig = MakeRig(allocator);
    CHECK(rig.Mixer().AcquireEffect(Move(wide.Value())).Error() == ErrorCode::InvalidArgument);
}

// 믹서 꼬리 규칙: IR 무음 구간(2048 frame)이 autoDisableFrames(512)보다 길어도 자동 비활성이 꼬리를
// 끊지 않는다(판정에 TailFrames — 3.56.2절). 꼬리가 다 나온 뒤에는 꺼진다.
TEST(Audio_ConvolutionMixerTail) {
    SystemAllocator allocator;
    constexpr uint32 EchoFrame = 2048;
    constexpr float EchoGain = 0.5f;
    constexpr float MonoPan = 0.5f;
    ImpulseData data(allocator);
    Prepare(data, 2, EchoFrame + 1);
    for (uint32 channel = 0; channel < 2; ++channel) {
        data.Channel(channel)[0] = 1.0f;
        data.Channel(channel)[EchoFrame] = EchoGain;
    }

    ConvolutionRig rig(Partition(data, Block, allocator), allocator);
    REQUIRE(rig.Publish());
    REQUIRE(rig.Play());
    Array<float> left = rig.RenderLeft(12, allocator);
    CHECK(Near(left[0], MonoPan));
    CHECK(Near(left[EchoFrame], EchoGain * MonoPan));
    left = rig.RenderLeft(12, allocator);
    CHECK(rig.rig.Mixer().IsBusTailSilent(rig.bus));
    CHECK(rig.rig.Mixer().Counters().disabledBuses == 1);
}

// 재개 Reset: fade 0으로 건너뛴 체인이 다시 돌면 효과 상태를 지운다(얼어 있던 echo가 나지 않는다).
TEST(Audio_ConvolutionResumeResets) {
    SystemAllocator allocator;
    constexpr uint32 EchoFrame = 1024;
    ImpulseData data(allocator);
    Prepare(data, 2, EchoFrame + 1);
    data.Channel(0)[EchoFrame] = 1.0f;
    data.Channel(1)[EchoFrame] = 1.0f;
    ConvolutionRig rig(Partition(data, Block, allocator), allocator);
    REQUIRE(rig.Publish());
    REQUIRE(rig.Play());
    (void)rig.RenderLeft(1, allocator);
    rig.link.effects.chains[0].fadeTarget = 0.0f;
    REQUIRE(rig.Publish());
    (void)rig.RenderLeft(1, allocator);
    const uint64 resets = rig.rig.Mixer().Counters().effectResets;
    rig.link.effects.chains[0].fadeTarget = 1.0f;
    REQUIRE(rig.Publish());
    Array<float> left = rig.RenderLeft(6, allocator);
    bool quiet = true;
    for (usize frame = 0; frame < left.Size(); ++frame) {
        quiet = quiet && left[frame] == 0.0f;
    }

    CHECK(quiet);
    CHECK(rig.rig.Mixer().Counters().effectResets == resets + 1);
}

// 오프라인 재현: 같은 IR·입력이면 새로 만든 효과 둘의 출력이 bit 단위로 같다.
TEST(Audio_ConvolutionDeterministic) {
    SystemAllocator allocator;
    RandomStream random(5);
    ImpulseData data(allocator);
    Prepare(data, 2, 700);
    for (uint32 channel = 0; channel < 2; ++channel) {
        for (uint32 frame = 0; frame < 700; ++frame) {
            data.Channel(channel)[frame] = random.NextFloatInRange(-0.1f, 0.1f);
        }
    }

    SharedPtr<const PartitionedImpulse> impulse = Partition(data, 512, allocator);
    ConvolutionEffectLayout layout;
    layout.partitionFrames = 512;
    UniquePtr<AudioEffect> first = MakeEffect(impulse, 2, Values(), layout, allocator);
    UniquePtr<AudioEffect> second = MakeEffect(impulse, 2, Values(), layout, allocator);
    PlanarBuffer input = audiotest::MakeBuffer(2, Block, allocator);
    PlanarBuffer a = audiotest::MakeBuffer(2, Block, allocator);
    PlanarBuffer b = audiotest::MakeBuffer(2, Block, allocator);
    bool same = true;
    for (uint32 block = 0; block < 8; ++block) {
        audiotest::FillRandom(input.View(Block), random);
        first->Process(input.View(Block), nullptr, a.View(Block));
        second->Process(input.View(Block), nullptr, b.View(Block));
        same = same && audiotest::BitEqual(a.View(Block), b.View(Block));
    }

    CHECK(same);
}

} // namespace convolution_effect_tests_file
