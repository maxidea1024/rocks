#include "AudioTestSupport.h"

#include <Audio/AudioEffect.h>
#include <Audio/AudioOutputDevice.h>
#include <Audio/AudioOutputRing.h>
#include <Audio/ChannelMap.h>
#include <Audio/OfflineAudioRender.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AU9a1 다채널 시험이다(Docs/Design/AudioSystem 3.50절): 레이아웃 표(Quad), UE 2D 채널 맵(AC-3
// 표를 따로 옮겨 대조), 믹서 다채널 출력·downmix·center 전용·다채널 방위각의 2D 대체·Quad 패닝,
// 위치 기준 stereo 다운믹스(Quad 버스)·리버브 quad 칸, 장치 위치로 레이아웃 고르기·장치 칸
// 대응·출력 링 순서 바꾸기·Null 장치 마스크.
using namespace rocks;
namespace audio_multichannel_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Block = 256;
constexpr uint32 ClipFrames = 4096;
constexpr float Tolerance = 1.0e-5f;
constexpr float Ac3 = 0.707f;

// UE 5.8 SignalProcessing/Private/ChannelMap.cpp 표(행 = UE 출력 칸, 열 = FL FR FC LFE SL SR BL
// BR — 7.1은 Microsoft 표)다. 구현과 따로 옮겨 둔다(기준은 UE다).
constexpr float UeToMono[1][8] = {{0.707f, 0.707f, 1.0f, 0.0f, 0.5f, 0.5f, 0.5f, 0.5f}};
constexpr float UeToStereo[2][8] = {{1.0f, 0.0f, 0.707f, 0.0f, 0.707f, 0.0f, 0.707f, 0.0f},
                                    {0.0f, 1.0f, 0.707f, 0.0f, 0.0f, 0.707f, 0.0f, 0.707f}};
constexpr float UeToQuad[4][8] = {{1.0f, 0.0f, 0.707f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
                                  {0.0f, 1.0f, 0.707f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
                                  {0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f},
                                  {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f}};
constexpr float UeTo51[6][8] = {{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
                                {0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
                                {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
                                {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f},
                                {0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f},
                                {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f}};

// UE 입력 열(채널 수 N의 칸 i → 표의 열 — quad는 0·1·4·5, 그 밖은 i)이다.
uint32 UeInputColumn(uint32 channels, uint32 index) noexcept {
    constexpr uint32 QuadColumns[] = {0, 1, 4, 5};
    return channels == 4 ? QuadColumns[index] : index;
}

float UeGain(ChannelLayout output, uint32 inputChannels, uint32 input, uint32 out) noexcept {
    const uint32 column = UeInputColumn(inputChannels, input);
    switch (output) {
    case ChannelLayout::Mono:
        return UeToMono[out][column];
    case ChannelLayout::Stereo:
        return UeToStereo[out][column];
    case ChannelLayout::Quad:
        return UeToQuad[out][column];
    case ChannelLayout::Surround51:
        return UeTo51[out][column];
    case ChannelLayout::Surround71:
        return out == column ? 1.0f : 0.0f;
    }

    return -1.0f;
}

bool Near(float actual, float expected, float tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

AudioMixerConfig ConfigOf(ChannelLayout layout) noexcept {
    AudioMixerConfig config;
    config.blockFrames = Block;
    config.layout = layout;
    config.masterLimiterEnabled = false;
    config.maxVoices = 8;
    config.maxClips = 4;
    return config;
}

OfflineAudioRender MakeRig(ChannelLayout layout, Allocator& allocator) noexcept {
    auto created = OfflineAudioRender::TryCreate(ConfigOf(layout), allocator);
    if (!created) {
        platform::Fatal("Audio multichannel test configuration was rejected");
    }

    return Move(created.Value());
}

// 칸 c의 값이 levels[c]인 상수 clip이다.
struct ConstantClip {
    ConstantClip(uint32 channelCount, const float* levels, Allocator& allocator) noexcept
        : samples(allocator), channels(channelCount) {
        if (!samples.TryResize(static_cast<usize>(channelCount) * ClipFrames)) {
            platform::Fatal("Audio multichannel test clip allocation failed");
        }

        for (uint32 channel = 0; channel < channelCount; ++channel) {
            for (uint32 frame = 0; frame < ClipFrames; ++frame) {
                samples[static_cast<usize>(channel) * ClipFrames + frame] = levels[channel];
            }
        }
    }

    AudioClipId Register(AudioMixer& mixer) const noexcept {
        AudioClipDesc desc;
        desc.channelCount = channels;
        desc.frameCount = ClipFrames;
        desc.sampleRate = DefaultMixSampleRate;
        for (uint32 channel = 0; channel < channels; ++channel) {
            desc.channels[channel] = samples.Data() + static_cast<usize>(channel) * ClipFrames;
        }

        auto registered = mixer.RegisterClip(desc);
        if (!registered) {
            platform::Fatal("Audio multichannel test clip was rejected");
        }

        return registered.Value();
    }

    Array<float> samples;
    uint32 channels;
};

AudioVoiceHandle Play(OfflineAudioRender& rig, AudioClipId clip,
                      const AudioVoiceParams& params = AudioVoiceParams{},
                      const AudioVoiceRoute& route = AudioMixer::MasterRoute()) noexcept {
    auto voice = rig.Mixer().AcquireVoice();
    if (!voice) {
        platform::Fatal("Audio multichannel test voice was not acquired");
    }

    auto play = rig.Mixer().PreparePlay(voice.Value(), clip, 0, true, params, route);
    if (!play || !rig.Submit(play.Value())) {
        platform::Fatal("Audio multichannel test play was rejected");
    }

    return voice.Value();
}

Array<float> Render(OfflineAudioRender& rig, uint32 blocks, Allocator& allocator) noexcept {
    Array<float> output(allocator);
    const usize floats = static_cast<usize>(blocks) * Block * rig.Mixer().OutputChannelCount();
    if (!output.TryResize(floats) ||
        !rig.Render(Span<float>(output.Data(), output.Size()), blocks)) {
        platform::Fatal("Audio multichannel test render failed");
    }

    return output;
}

// frame의 칸 값이다(교차).
float At(const OfflineAudioRender& rig, const Array<float>& output, uint32 frame,
         uint32 channel) noexcept {
    return output[static_cast<usize>(frame) * rig.Mixer().OutputChannelCount() + channel];
}

// 입력 첫 frame을 기록하고 0을 내는 stereo 입력 효과다(위치 기준 다운믹스 관찰).
class StereoProbe final : public AudioEffect {
public:
    explicit StereoProbe(uint32 channels) noexcept : channels_(channels) {
    }

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::Eq;
    }

    void SetParameters(const AudioEffectParams& params) noexcept override {
        (void)params;
    }

    void Process(const PlanarConstView& input, const PlanarConstView* key,
                 const PlanarView& output) noexcept override {
        (void)key;
        capturedChannels = input.channelCount;
        for (uint32 channel = 0; channel < input.channelCount; ++channel) {
            captured[channel] = input.channels[channel][0];
        }

        for (uint32 channel = 0; channel < output.channelCount; ++channel) {
            for (uint32 frame = 0; frame < output.frameCount; ++frame) {
                output.channels[channel][frame] = 0.0f;
            }
        }
    }

    uint32 InputChannelOverride() const noexcept override {
        return 2;
    }

    void Reset() noexcept override {
    }

    uint32 Channels() const noexcept override {
        return channels_;
    }

    uint32 MaxFrames() const noexcept override {
        return Block;
    }

    float captured[MaxOutputChannels] = {};
    uint32 capturedChannels = 0;

private:
    uint32 channels_ = 0;
};

AudioBusHandle BusWith(AudioMixer& mixer, AudioEffectHandle effect) noexcept {
    auto bus = mixer.AcquireBus();
    if (!bus) {
        platform::Fatal("Audio multichannel test bus was not acquired");
    }

    AudioBusLink link;
    link.bus = bus.Value();
    link.parent = AudioMixer::MasterBus();
    link.effects.chainCount = 1;
    link.effects.chains[0].id = 1;
    link.effects.chains[0].effectCount = 1;
    link.effects.chains[0].effects[0] = effect;
    if (!mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1))) {
        platform::Fatal("Audio multichannel test bus plan was rejected");
    }

    return bus.Value();
}

AudioVoiceRoute RouteTo(AudioBusHandle bus) noexcept {
    AudioVoiceRoute route;
    route.sendCount = 1;
    route.sends[0].bus = bus;
    route.sends[0].level = 1.0f;
    route.sends[0].stage = AudioSendStage::PostAttenuation;
    return route;
}

} // namespace

// 레이아웃 표: Quad는 FL FR SL SR, 칸 → 위치·위치 → 칸, clip 채널 수 1·2·4·6·8.
TEST(Audio_Multichannel_LayoutTable) {
    CHECK(ChannelCount(ChannelLayout::Quad) == 4);
    CHECK(ChannelAt(ChannelLayout::Quad, 2) == AudioChannel::SideLeft);
    CHECK(ChannelAt(ChannelLayout::Quad, 3) == AudioChannel::SideRight);
    CHECK(ChannelAt(ChannelLayout::Quad, 4) == AudioChannel::None);
    CHECK(ChannelAt(ChannelLayout::Mono, 0) == AudioChannel::FrontCenter);
    CHECK(ChannelAt(ChannelLayout::Surround71, 6) == AudioChannel::BackLeft);
    CHECK(ChannelIndexOf(ChannelLayout::Quad, AudioChannel::SideRight) == 3);
    CHECK(ChannelIndexOf(ChannelLayout::Quad, AudioChannel::FrontCenter) == 4);
    CHECK(!HasChannel(ChannelLayout::Stereo, AudioChannel::FrontCenter));
    for (uint32 channels = 0; channels <= 9; ++channels) {
        const bool supported =
            channels == 1 || channels == 2 || channels == 4 || channels == 6 || channels == 8;
        CHECK(IsSupportedClipChannelCount(channels) == supported);
    }
}

// 2D 채널 맵이 UE 표와 같다(출력 다섯 × 입력 1·2·4·6·8). mono는 FL·FR 0.5, centerOnly는 center가
// 있는 출력에서만 FC 1이다(Quad·Stereo는 FL·FR 0.5 그대로).
TEST(Audio_Multichannel_ChannelMapMatchesUe) {
    const ChannelLayout outputs[] = {ChannelLayout::Mono, ChannelLayout::Stereo,
                                     ChannelLayout::Quad, ChannelLayout::Surround51,
                                     ChannelLayout::Surround71};
    const uint32 inputs[] = {2, 4, 6, 8};
    bool same = true;
    for (const ChannelLayout output : outputs) {
        for (const uint32 input : inputs) {
            ChannelMapMatrix map;
            REQUIRE(Make2DChannelMap(input, output, false, map));
            for (uint32 source = 0; source < input; ++source) {
                for (uint32 out = 0; out < ChannelCount(output); ++out) {
                    same = same && map.gains[source][out] == UeGain(output, input, source, out);
                }
            }
        }

        for (const bool centerOnly : {false, true}) {
            ChannelMapMatrix mono;
            REQUIRE(Make2DChannelMap(1, output, centerOnly, mono));
            const bool center = HasChannel(output, AudioChannel::FrontCenter);
            for (uint32 out = 0; out < ChannelCount(output); ++out) {
                const AudioChannel position = ChannelAt(output, out);
                float expected = 0.0f;
                if (output == ChannelLayout::Mono) {
                    expected = 1.0f;
                } else if (centerOnly && center) {
                    expected = position == AudioChannel::FrontCenter ? 1.0f : 0.0f;
                } else if (position == AudioChannel::FrontLeft ||
                           position == AudioChannel::FrontRight) {
                    expected = 0.5f;
                }

                same = same && mono.gains[0][out] == expected;
            }
        }
    }

    CHECK(same);
    ChannelMapMatrix bad;
    CHECK(Make2DChannelMap(3, ChannelLayout::Stereo, false, bad).Error() == ErrorCode::Unsupported);
}

// 믹서: 6채널 상수 clip을 Stereo로 AC-3 downmix하고, 5.1·7.1·Quad 출력의 칸 값이 행렬 곱이다.
TEST(Audio_Multichannel_MixerDownmixAndLayouts) {
    SystemAllocator allocator;
    const float levels[] = {0.1f, 0.2f, 0.05f, 0.3f, 0.04f, 0.06f, 0.07f, 0.08f};
    {
        OfflineAudioRender rig = MakeRig(ChannelLayout::Stereo, allocator);
        const ConstantClip clip(6, levels, allocator);
        (void)Play(rig, clip.Register(rig.Mixer()));
        const Array<float> output = Render(rig, 2, allocator);
        CHECK(Near(At(rig, output, 300, 0), 0.1f + Ac3 * 0.05f + Ac3 * 0.04f));
        CHECK(Near(At(rig, output, 300, 1), 0.2f + Ac3 * 0.05f + Ac3 * 0.06f));
    }

    for (const ChannelLayout layout :
         {ChannelLayout::Quad, ChannelLayout::Surround51, ChannelLayout::Surround71}) {
        OfflineAudioRender rig = MakeRig(layout, allocator);
        const ConstantClip clip(8, levels, allocator);
        (void)Play(rig, clip.Register(rig.Mixer()));
        const Array<float> output = Render(rig, 2, allocator);
        for (uint32 out = 0; out < ChannelCount(layout); ++out) {
            float expected = 0.0f;
            for (uint32 source = 0; source < 8; ++source) {
                expected += levels[source] * UeGain(layout, 8, source, out);
            }

            CHECK(Near(At(rig, output, 300, out), expected));
        }
    }
}

// center 전용: 5.1 출력에서 mono 2D는 FC만, Quad 출력에서는 FL·FR 0.5다.
TEST(Audio_Multichannel_CenterChannelOnly) {
    SystemAllocator allocator;
    const float one[] = {1.0f};
    AudioVoiceParams params;
    params.centerChannelOnly = true;
    {
        OfflineAudioRender rig = MakeRig(ChannelLayout::Surround51, allocator);
        const ConstantClip clip(1, one, allocator);
        (void)Play(rig, clip.Register(rig.Mixer()), params);
        const Array<float> output = Render(rig, 2, allocator);
        for (uint32 out = 0; out < 6; ++out) {
            CHECK(At(rig, output, 300, out) == (out == 2 ? 1.0f : 0.0f));
        }
    }

    {
        OfflineAudioRender rig = MakeRig(ChannelLayout::Quad, allocator);
        const ConstantClip clip(1, one, allocator);
        (void)Play(rig, clip.Register(rig.Mixer()), params);
        const Array<float> output = Render(rig, 2, allocator);
        CHECK(At(rig, output, 300, 0) == 0.5f && At(rig, output, 300, 1) == 0.5f);
        CHECK(At(rig, output, 300, 2) == 0.0f && At(rig, output, 300, 3) == 0.0f);
    }
}

// 다채널 clip의 방위각 요청은 2D 채널 맵으로 바뀐다(UE IsUsing3DPanning — 거부하지 않고
// clampedParams가 오른다). Quad 출력의 방위각 250°는 SL 칸 하나다.
TEST(Audio_Multichannel_AzimuthDowngradeAndQuadPanning) {
    SystemAllocator allocator;
    const float levels[] = {0.1f, 0.2f, 0.05f, 0.3f, 0.04f, 0.06f};
    AudioVoiceParams azimuth;
    azimuth.panMode = AudioPanMode::Azimuth;
    azimuth.azimuthDegrees = 90.0f;
    {
        OfflineAudioRender rig = MakeRig(ChannelLayout::Stereo, allocator);
        const ConstantClip clip(6, levels, allocator);
        (void)Play(rig, clip.Register(rig.Mixer()), azimuth);
        const Array<float> output = Render(rig, 2, allocator);
        CHECK(Near(At(rig, output, 300, 0), 0.1f + Ac3 * 0.05f + Ac3 * 0.04f));
        CHECK(rig.Mixer().Counters().clampedParams >= 1);
    }

    {
        const float one[] = {1.0f};
        OfflineAudioRender rig = MakeRig(ChannelLayout::Quad, allocator);
        const ConstantClip clip(1, one, allocator);
        AudioVoiceParams left;
        left.panMode = AudioPanMode::Azimuth;
        left.azimuthDegrees = 250.0f;
        (void)Play(rig, clip.Register(rig.Mixer()), left);
        const Array<float> output = Render(rig, 2, allocator);
        CHECK(Near(At(rig, output, 300, 2), 1.0f));
        CHECK(Near(At(rig, output, 300, 0), 0.0f) && Near(At(rig, output, 300, 1), 0.0f) &&
              Near(At(rig, output, 300, 3), 0.0f));
    }
}

// 위치 기준 stereo 다운믹스(교차 검증 반영): Quad 버스의 SL·SR(칸 2·3)이 AC-3 SL·SR 열로 간다.
TEST(Audio_Multichannel_QuadBusStereoDownmix) {
    SystemAllocator allocator;
    OfflineAudioRender rig = MakeRig(ChannelLayout::Quad, allocator);
    AudioMixer& mixer = rig.Mixer();
    auto made = UniquePtr<StereoProbe>::TryMake(allocator, mixer.OutputChannelCount());
    REQUIRE(made);
    StereoProbe* probe = made.Value().Get();
    auto acquired = mixer.AcquireEffect(UniquePtr<AudioEffect>(Move(made.Value())));
    REQUIRE(acquired);
    const AudioBusHandle bus = BusWith(mixer, acquired.Value());
    const float levels[] = {0.1f, 0.2f, 0.3f, 0.4f};
    const ConstantClip clip(4, levels, allocator);
    (void)Play(rig, clip.Register(mixer), AudioVoiceParams{}, RouteTo(bus));
    (void)Render(rig, 2, allocator);
    REQUIRE(probe->capturedChannels == 2);
    CHECK(Near(probe->captured[0], 0.1f + Ac3 * 0.3f));
    CHECK(Near(probe->captured[1], 0.2f + Ac3 * 0.4f));
}

// 리버브 quad 칸: 5.1은 SL·SR(칸 4·5), 7.1은 BL·BR(칸 6·7 — UE 칸 4·5), Quad는 stereo만이다.
TEST(Audio_Multichannel_ReverbSurroundChannels) {
    SystemAllocator allocator;
    const float one[] = {1.0f};
    struct Case {
        ChannelLayout layout;
        uint32 surroundLeft;
        uint32 silentLeft;
    };
    const Case cases[] = {{ChannelLayout::Surround51, 4, 2},
                          {ChannelLayout::Surround71, 6, 4},
                          {ChannelLayout::Quad, 0, 2}};
    for (const Case& item : cases) {
        OfflineAudioRender rig = MakeRig(item.layout, allocator);
        AudioMixer& mixer = rig.Mixer();
        AudioEffectParams reverb = MakeAudioEffectParams(AudioEffectKind::Reverb);
        reverb.reverb.dryLevel = 0.0f;
        reverb.reverb.quad = ReverbQuadBehavior::QuadMatched;
        auto created = CreateAudioEffect(reverb, DefaultMixSampleRate, mixer.OutputChannelCount(),
                                         Block, allocator);
        REQUIRE(created);
        auto effect = mixer.AcquireEffect(Move(created.Value()));
        REQUIRE(effect);
        const AudioBusHandle bus = BusWith(mixer, effect.Value());
        const ConstantClip clip(1, one, allocator);
        (void)Play(rig, clip.Register(mixer), AudioVoiceParams{}, RouteTo(bus));
        const Array<float> output = Render(rig, 16, allocator);
        float peaks[MaxOutputChannels] = {};
        const uint32 channels = mixer.OutputChannelCount();
        for (usize index = 0; index < output.Size(); ++index) {
            float& peak = peaks[index % channels];
            peak = math::Max(peak, math::Abs(output[index]));
        }

        CHECK(peaks[0] > 0.0f && peaks[1] > 0.0f);
        if (item.layout == ChannelLayout::Quad) {
            CHECK(peaks[2] == 0.0f && peaks[3] == 0.0f);
        } else {
            CHECK(peaks[item.surroundLeft] > 0.0f && peaks[item.surroundLeft + 1] > 0.0f);
            CHECK(peaks[item.silentLeft] == 0.0f && peaks[item.silentLeft + 1] == 0.0f);
        }
    }
}

// 장치 위치로 레이아웃 고르기와 칸 수 대체 규칙이다.
TEST(Audio_Multichannel_ChooseDeviceLayout) {
    using C = AudioChannel;
    const C side71[] = {C::FrontLeft, C::FrontRight, C::FrontCenter, C::LowFrequency,
                        C::BackLeft,  C::BackRight,  C::SideLeft,    C::SideRight};
    CHECK(ChooseDeviceLayout(8, Span<const C>(side71)) == ChannelLayout::Surround71);
    const C back51[] = {C::FrontLeft,    C::FrontRight, C::FrontCenter,
                        C::LowFrequency, C::BackLeft,   C::BackRight};
    CHECK(ChooseDeviceLayout(6, Span<const C>(back51)) == ChannelLayout::Surround51);
    const C quad[] = {C::FrontLeft, C::FrontRight, C::BackLeft, C::BackRight};
    CHECK(ChooseDeviceLayout(4, Span<const C>(quad)) == ChannelLayout::Quad);
    const C three[] = {C::FrontLeft, C::FrontRight, C::FrontCenter};
    CHECK(ChooseDeviceLayout(3, Span<const C>(three)) == ChannelLayout::Stereo);
    const C mono[] = {C::FrontCenter};
    CHECK(ChooseDeviceLayout(1, Span<const C>(mono)) == ChannelLayout::Mono);
    const ChannelLayout byCount[] = {ChannelLayout::Mono,       ChannelLayout::Mono,
                                     ChannelLayout::Stereo,     ChannelLayout::Stereo,
                                     ChannelLayout::Quad,       ChannelLayout::Quad,
                                     ChannelLayout::Surround51, ChannelLayout::Surround51,
                                     ChannelLayout::Surround71, ChannelLayout::Surround71};
    for (uint32 count = 1; count <= 9; ++count) {
        CHECK(ChooseDeviceLayout(count, Span<const C>()) == byCount[count]);
    }
}

// 장치 칸 대응: 같은 위치, 5.1 back 마스크는 SL → BL, 남는 장치 칸 0, 잇지 못한 레이아웃 칸 bit.
TEST(Audio_Multichannel_MapDeviceChannels) {
    using C = AudioChannel;
    uint8 map[MaxDeviceChannels] = {};
    const C side71[] = {C::FrontLeft, C::FrontRight, C::FrontCenter, C::LowFrequency,
                        C::BackLeft,  C::BackRight,  C::SideLeft,    C::SideRight};
    CHECK(MapDeviceChannels(ChannelLayout::Surround71, 8, Span<const C>(side71),
                            Span<uint8>(map, 8)) == 0);
    CHECK(map[4] == 6 && map[5] == 7 && map[6] == 4 && map[7] == 5);

    const C back51[] = {C::FrontLeft,    C::FrontRight, C::FrontCenter,
                        C::LowFrequency, C::BackLeft,   C::BackRight};
    CHECK(MapDeviceChannels(ChannelLayout::Surround51, 6, Span<const C>(back51),
                            Span<uint8>(map, 6)) == 0);
    CHECK(map[4] == 4 && map[5] == 5);

    // 7.1을 back 5.1 장치에 강제하면 SL·SR은 갈 곳이 없다.
    CHECK(MapDeviceChannels(ChannelLayout::Surround71, 6, Span<const C>(back51),
                            Span<uint8>(map, 6)) == ((1u << 4) | (1u << 5)));

    const C three[] = {C::FrontLeft, C::FrontRight, C::FrontCenter};
    CHECK(MapDeviceChannels(ChannelLayout::Stereo, 3, Span<const C>(three), Span<uint8>(map, 3)) ==
          0);
    CHECK(map[0] == 0 && map[1] == 1 && map[2] == SilentDeviceChannel);

    // 위치를 모르는 장치는 칸 번호 그대로, 남는 칸은 0이다.
    CHECK(MapDeviceChannels(ChannelLayout::Stereo, 5, Span<const C>(), Span<uint8>(map, 5)) == 0);
    CHECK(map[0] == 0 && map[1] == 1 && map[4] == SilentDeviceChannel);
}

// 출력 링 순서 바꾸기: 장치 칸 → 링 칸 표로 채우고 없는 칸·16칸 뒤는 0이다.
TEST(Audio_Multichannel_RingDeviceMap) {
    SystemAllocator allocator;
    AudioOutputRing ring;
    REQUIRE(ring.Initialize(allocator, MinOutputBufferCount, 4, 2, nullptr));
    Span<float> slot = ring.BeginWrite();
    for (uint32 frame = 0; frame < 4; ++frame) {
        slot[frame * 2] = 1.0f + static_cast<float>(frame);
        slot[frame * 2 + 1] = -1.0f - static_cast<float>(frame);
    }

    ring.CommitWrite();
    constexpr uint32 Device = 18;
    uint8 map[MaxDeviceChannels] = {};
    for (uint8& entry : map) {
        entry = SilentDeviceChannel;
    }

    map[1] = 0;
    map[3] = 1;
    CHECK(ring.SetDeviceMap(Device, Span<const uint8>(map, 3)).Error() ==
          ErrorCode::InvalidArgument);
    map[5] = 7;
    CHECK(ring.SetDeviceMap(Device, Span<const uint8>(map)).Error() == ErrorCode::InvalidArgument);
    map[5] = SilentDeviceChannel;
    REQUIRE(ring.SetDeviceMap(Device, Span<const uint8>(map)));

    float out[4 * Device] = {};
    for (float& value : out) {
        value = 9.0f;
    }

    AudioOutputView view;
    view.data = out;
    view.frames = 4;
    view.channels = Device;
    ring.Read(view);
    bool placed = true;
    for (uint32 frame = 0; frame < 4; ++frame) {
        for (uint32 channel = 0; channel < Device; ++channel) {
            float expected = 0.0f;
            if (channel == 1) {
                expected = 1.0f + static_cast<float>(frame);
            } else if (channel == 3) {
                expected = -1.0f - static_cast<float>(frame);
            }

            placed = placed && out[frame * Device + channel] == expected;
        }
    }

    CHECK(placed);
    CHECK(ring.CountersSnapshot().underrunFrames == 0);
}

// Int16 장치 + 비항등 대응: 순서 바꾸기와 Int16 변환이 함께 된다(없는 칸 0).
TEST(Audio_Multichannel_RingDeviceMapInt16) {
    SystemAllocator allocator;
    AudioOutputRing ring;
    REQUIRE(ring.Initialize(allocator, MinOutputBufferCount, 2, 2, nullptr));
    Span<float> slot = ring.BeginWrite();
    slot[0] = 0.5f;
    slot[1] = -0.25f;
    slot[2] = 1.0f;
    slot[3] = -1.0f;
    ring.CommitWrite();
    const uint8 map[] = {1, SilentDeviceChannel, 0};
    REQUIRE(ring.SetDeviceMap(3, Span<const uint8>(map)));
    int16 out[6] = {};
    AudioOutputView view;
    view.data = out;
    view.frames = 2;
    view.channels = 3;
    view.format = AudioSampleFormat::Int16;
    ring.Read(view);
    CHECK(out[0] == -8192 && out[1] == 0 && out[2] == 16384);
    CHECK(out[3] == -32767 && out[4] == 0 && out[5] == 32767);
}

// Null 장치 마스크(Windows 7.1 순서 FL FR FC LFE BL BR SL SR)로 장치 기본 채널을 열면 7.1을 고르고
// 믹서 SL 칸이 장치 칸 6으로 간다.
TEST(Audio_Multichannel_NullDeviceMask) {
    SystemAllocator allocator;
    using C = AudioChannel;
    AudioOutputDeviceOptions options;
    options.renderMode = AudioRenderMode::Manual;
    options.nullMode = NullAudioOutputMode::Manual;
    options.nullDeviceChannels = 8;
    const C side71[] = {C::FrontLeft, C::FrontRight, C::FrontCenter, C::LowFrequency,
                        C::BackLeft,  C::BackRight,  C::SideLeft,    C::SideRight};
    for (uint32 index = 0; index < 8; ++index) {
        options.nullDevicePositions[index] = side71[index];
    }

    AudioOutputRequest request;
    request.sampleRate = DefaultMixSampleRate;
    request.callbackFrames = Block;
    request.deviceChannels = true;
    auto opened = AudioOutputDevice::TryOpen(ConfigOf(ChannelLayout::Stereo), nullptr, request,
                                             options, allocator);
    REQUIRE(opened);
    AudioOutputDevice& device = *opened.Value();
    CHECK(device.Info().format.layout == ChannelLayout::Surround71);
    CHECK(device.Info().format.deviceChannels == 8);
    CHECK(device.Mixer().OutputChannelCount() == 8);

    const float levels[] = {0.1f, 0.2f, 0.05f, 0.3f, 0.04f, 0.06f, 0.07f, 0.08f};
    const ConstantClip clip(8, levels, allocator);
    auto voice = device.Mixer().AcquireVoice();
    REQUIRE(voice);
    auto play = device.Mixer().PreparePlay(voice.Value(), clip.Register(device.Mixer()), 0, true,
                                           AudioVoiceParams{});
    REQUIRE(play);
    REQUIRE(device.Submit(play.Value()));
    Array<float> captured(allocator);
    REQUIRE(captured.TryResize(static_cast<usize>(Block) * 4 * 8));
    device.NullOutput()->CaptureTo(Span<float>(captured.Data(), captured.Size()));
    for (uint32 pump = 0; pump < 4; ++pump) {
        device.NullOutput()->Pump(Block);
        device.RenderAvailable();
    }

    // 끝 쪽 frame에서 장치 칸 4(BL) = 믹서 BL(0.07), 칸 6(SL) = 믹서 SL(0.04)이다.
    const usize frame = static_cast<usize>(Block) * 3 + 10;
    CHECK(Near(captured[frame * 8 + 4], 0.07f));
    CHECK(Near(captured[frame * 8 + 6], 0.04f));
    CHECK(Near(captured[frame * 8 + 2], 0.05f));
}

} // namespace audio_multichannel_tests_file
