#include "AudioTestSupport.h"

#include <Audio/AudioEffect.h>
#include <Audio/OfflineAudioRender.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AU7g2a 믹서 버스 효과 체인 시험이다(Docs/Design/AudioSystem 3.47.6·3.47.7절): 효과 칸 규칙, 체인
// 출력 = 효과 직접 출력, 효과 dry·차례, wet(체인 있을 때만), stereo 다운믹스, 교차 페이드, key 버스
// (위상 정렬 — 같은 블록), plan 규칙, 자동 비활성·꼬리 표지, 무할당. 렌더는 OfflineAudioRender로
// 블록마다 직접 한다(시간 대기 없음). mono clip의 Direct 패닝은 양쪽 0.5다.
using namespace rocks;
namespace audio_mixer_effect_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Block = 256;
constexpr uint32 ClipFrames = 8192;
constexpr uint32 ShortClipFrames = 512;
constexpr float DirectGain = 0.5f;
constexpr float Tolerance = 1.0e-5f;

struct Signals {
    Signals() noexcept {
        for (uint32 frame = 0; frame < ClipFrames; ++frame) {
            ones[frame] = 1.0f;
            alternating[frame] = frame % 3 == 0 ? 1.0f : -0.5f;
        }
    }

    float ones[ClipFrames];
    float alternating[ClipFrames];
};

AudioMixerConfig ConfigOf(ChannelLayout layout = ChannelLayout::Stereo) noexcept {
    AudioMixerConfig config;
    config.blockFrames = Block;
    config.layout = layout;
    config.masterLimiterEnabled = false;
    config.maxVoices = 8;
    config.maxClips = 4;
    config.maxEffects = 16;
    return config;
}

OfflineAudioRender MakeRig(const AudioMixerConfig& config, Allocator& allocator) noexcept {
    auto created = OfflineAudioRender::TryCreate(config, allocator);
    if (!created) {
        platform::Fatal("Audio effect chain test configuration was rejected");
    }

    return Move(created.Value());
}

AudioClipId RegisterMono(AudioMixer& mixer, const float* samples,
                         uint32 frames = ClipFrames) noexcept {
    AudioClipDesc desc;
    desc.channels[0] = samples;
    desc.channelCount = 1;
    desc.frameCount = frames;
    desc.sampleRate = DefaultMixSampleRate;
    auto registered = mixer.RegisterClip(desc);
    if (!registered) {
        platform::Fatal("Audio effect chain test clip was rejected");
    }

    return registered.Value();
}

AudioBusHandle AcquireBusOrDie(AudioMixer& mixer) noexcept {
    auto bus = mixer.AcquireBus();
    if (!bus) {
        platform::Fatal("Audio effect chain test bus was not acquired");
    }

    return bus.Value();
}

AudioVoiceRoute RouteTo(AudioBusHandle bus) noexcept {
    AudioVoiceRoute route;
    route.sendCount = 1;
    route.sends[0].bus = bus;
    route.sends[0].level = 1.0f;
    return route;
}

AudioVoiceHandle PlayRouted(OfflineAudioRender& rig, AudioClipId clip, AudioBusHandle bus,
                            bool loop = true, float gain = 1.0f) noexcept {
    auto voice = rig.Mixer().AcquireVoice();
    if (!voice) {
        platform::Fatal("Audio effect chain test voice was not acquired");
    }

    AudioVoiceParams params;
    params.gain = gain;
    auto play = rig.Mixer().PreparePlay(voice.Value(), clip, 0, loop, params, RouteTo(bus));
    if (!play || !rig.Submit(play.Value())) {
        platform::Fatal("Audio effect chain test play was rejected");
    }

    return voice.Value();
}

// blocks 블록을 렌더한다(교차 표본).
Array<float> Render(OfflineAudioRender& rig, uint32 blocks, Allocator& allocator) noexcept {
    Array<float> output(allocator);
    const usize floats = static_cast<usize>(blocks) * Block * rig.Mixer().OutputChannelCount();
    if (!output.TryResize(floats) ||
        !rig.Render(Span<float>(output.Data(), output.Size()), blocks)) {
        platform::Fatal("Audio effect chain test render failed");
    }

    return output;
}

float Sample(const OfflineAudioRender& rig, const Array<float>& output, uint32 frame,
             uint32 channel = 0) noexcept {
    return output[static_cast<usize>(frame) * rig.Mixer().OutputChannelCount() + channel];
}

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

AudioEffectHandle AddEffect(AudioMixer& mixer, const AudioEffectParams& params,
                            Allocator& allocator) noexcept {
    auto created = CreateAudioEffect(params, DefaultMixSampleRate, mixer.OutputChannelCount(),
                                     Block, allocator);
    if (!created) {
        platform::Fatal("Audio effect chain test effect was rejected");
    }

    auto acquired = mixer.AcquireEffect(Move(created.Value()));
    if (!acquired) {
        platform::Fatal("Audio effect chain test effect slot was not acquired");
    }

    return acquired.Value();
}

// 시험용 효과다: 입력의 블록 첫 frame을 기록하고, 통과(같은 채널) 또는 상수를 낸다.
class ProbeEffect final : public AudioEffect {
public:
    ProbeEffect(bool constant, float value, uint32 inputOverride, uint32 channels,
                uint32 maxFrames = Block) noexcept
        : constant_(constant), value_(value), override_(inputOverride), channels_(channels),
          maxFrames_(maxFrames) {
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
                output.channels[channel][frame] =
                    constant_ ? value_ : input.channels[channel][frame];
            }
        }

        ++calls;
    }

    uint32 InputChannelOverride() const noexcept override {
        return override_;
    }

    void Reset() noexcept override {
    }

    uint32 Channels() const noexcept override {
        return channels_;
    }

    uint32 MaxFrames() const noexcept override {
        return maxFrames_;
    }

    float captured[MaxOutputChannels] = {};
    uint32 capturedChannels = 0;
    uint32 calls = 0;

private:
    bool constant_ = false;
    float value_ = 0.0f;
    uint32 override_ = 0;
    uint32 channels_ = 0;
    uint32 maxFrames_ = 0;
};

ProbeEffect* AddProbe(AudioMixer& mixer, bool constant, float value, uint32 inputOverride,
                      AudioEffectHandle& handle, Allocator& allocator) noexcept {
    auto made = UniquePtr<ProbeEffect>::TryMake(allocator, constant, value, inputOverride,
                                                mixer.OutputChannelCount());
    if (!made) {
        platform::Fatal("Audio effect chain test probe was not allocated");
    }

    ProbeEffect* probe = made.Value().Get();
    auto acquired = mixer.AcquireEffect(UniquePtr<AudioEffect>(Move(made.Value())));
    if (!acquired) {
        platform::Fatal("Audio effect chain test probe slot was not acquired");
    }

    handle = acquired.Value();
    return probe;
}

AudioBusLink LinkWith(AudioBusHandle bus, AudioBusHandle parent,
                      Span<const AudioEffectHandle> effects, uint32 chainId = 1) noexcept {
    AudioBusLink link;
    link.bus = bus;
    link.parent = parent;
    if (effects.Size() != 0) {
        link.effects.chainCount = 1;
        AudioBusEffectChain& chain = link.effects.chains[0];
        chain.id = chainId;
        chain.effectCount = static_cast<uint32>(effects.Size());
        for (uint32 index = 0; index < effects.Size(); ++index) {
            chain.effects[index] = effects[index];
        }
    }

    return link;
}

// 같은 입력(블록마다 value 상수 채널 2개)을 효과에 직접 넣은 출력의 첫 채널이다.
Array<float> DirectEffect(const AudioEffectParams& params, const float* clip, uint32 blocks,
                          Allocator& allocator) noexcept {
    auto created = CreateAudioEffect(params, DefaultMixSampleRate, 2, Block, allocator);
    if (!created) {
        platform::Fatal("Audio effect chain test direct effect was rejected");
    }

    PlanarBuffer input = audiotest::MakeBuffer(2, Block, allocator);
    PlanarBuffer output = audiotest::MakeBuffer(2, Block, allocator);
    Array<float> out(allocator);
    for (uint32 block = 0; block < blocks; ++block) {
        for (uint32 channel = 0; channel < 2; ++channel) {
            for (uint32 frame = 0; frame < Block; ++frame) {
                input.View(Block).channels[channel][frame] =
                    clip[block * Block + frame] * DirectGain;
            }
        }

        created.Value()->Process(input.View(Block), nullptr, output.View(Block));
        for (uint32 frame = 0; frame < Block; ++frame) {
            CHECK(out.TryPushBack(output.View(Block).channels[0][frame]));
        }
    }

    return out;
}

} // namespace

// 효과 칸(3.47.6절): plan에 있거나 빠진 plan이 채택 전이면 놓지 못하고(Busy), 채택 ACK 뒤 효과를
// 돌려받는다. kind가 다르거나 범위 밖 값은 InvalidArgument, 낡은 handle은 StaleHandle이다.
TEST(Audio_MixerEffect_SlotRules) {
    SystemAllocator allocator;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioBusHandle bus = AcquireBusOrDie(mixer);
    const AudioEffectHandle eq =
        AddEffect(mixer, MakeAudioEffectParams(AudioEffectKind::Eq), allocator);
    CHECK(mixer.PublishEffectParams(eq, MakeAudioEffectParams(AudioEffectKind::Delay)).Error() ==
          ErrorCode::InvalidArgument);
    AudioEffectParams bad = MakeAudioEffectParams(AudioEffectKind::Eq);
    bad.eq.bandCount = MaxEqBands + 1;
    CHECK(mixer.PublishEffectParams(eq, bad).Error() == ErrorCode::InvalidArgument);
    CHECK(mixer.AcquireEffect(UniquePtr<AudioEffect>{}).Error() == ErrorCode::InvalidArgument);
    // 채널·최대 frame·입력 재정의가 맞지 않는 효과는 받지 않는다.
    const auto rejectsProbe = [&](uint32 inputOverride, uint32 channels,
                                  uint32 maxFrames) noexcept {
        auto made = UniquePtr<ProbeEffect>::TryMake(allocator, false, 0.0f, inputOverride, channels,
                                                    maxFrames);
        if (!made) {
            platform::Fatal("Audio effect chain test probe was not allocated");
        }

        return mixer.AcquireEffect(UniquePtr<AudioEffect>(Move(made.Value()))).Error() ==
               ErrorCode::InvalidArgument;
    };

    CHECK(rejectsProbe(0, 1, Block));
    CHECK(rejectsProbe(0, 2, Block / 2));
    CHECK(rejectsProbe(3, 2, Block));
    const AudioBusLink with =
        LinkWith(bus, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&eq, 1));
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&with, 1)));
    CHECK(mixer.ReleaseEffect(eq).Error() == ErrorCode::Busy);
    (void)Render(rig, 1, allocator);
    CHECK(mixer.Counters().activeEffects == 1);
    const AudioBusLink without = LinkWith(bus, AudioMixer::MasterBus(), {});
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&without, 1)));
    CHECK(mixer.ReleaseEffect(eq).Error() == ErrorCode::Busy);
    (void)Render(rig, 1, allocator);
    auto released = mixer.ReleaseEffect(eq);
    REQUIRE(released);
    CHECK(released.Value() && released.Value()->Kind() == AudioEffectKind::Eq);
    CHECK(mixer.ReleaseEffect(eq).Error() == ErrorCode::StaleHandle);
    CHECK(mixer.PublishEffectParams(eq, MakeAudioEffectParams(AudioEffectKind::Eq)).Error() ==
          ErrorCode::StaleHandle);
    CHECK(mixer.Counters().activeEffects == 0);
}

// 체인 하나(EQ)를 거친 버스 출력 = 같은 입력을 효과에 직접 넣은 출력(dry 0·wet 1·output 1). 효과
// 값 게시는 다음 블록부터 쓰인다.
TEST(Audio_MixerEffect_ChainMatchesDirectEffect) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioBusHandle bus = AcquireBusOrDie(mixer);
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Eq);
    params.eq.bandCount = 1;
    params.eq.bands[0] = {true, 2000.0f, 1.0f, 9.0f};
    const AudioEffectHandle eq = AddEffect(mixer, params, allocator);
    const AudioBusLink link =
        LinkWith(bus, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&eq, 1));
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
    (void)PlayRouted(rig, RegisterMono(mixer, signals.alternating), bus);
    const Array<float> output = Render(rig, 4, allocator);
    const Array<float> expected = DirectEffect(params, signals.alternating, 4, allocator);
    bool same = true;
    for (uint32 frame = 0; frame < 4 * Block; ++frame) {
        same = same && Near(Sample(rig, output, frame), expected[frame]);
    }

    CHECK(same);
    CHECK(mixer.Counters().effectsProcessed == 4);
}

// 효과 dry·차례(3.47.6절): 리버브 wet 0·dry 0.5는 입력의 절반을 낸다(효과 dry를 체인이 더한다).
// [delay, 리버브]는 지연한 입력의 절반이다.
TEST(Audio_MixerEffect_EffectDryAndOrder) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioBusHandle bus = AcquireBusOrDie(mixer);
    AudioEffectParams delay = MakeAudioEffectParams(AudioEffectKind::Delay);
    delay.delay.delayMs = 2.0f;
    AudioEffectParams reverb = MakeAudioEffectParams(AudioEffectKind::Reverb);
    reverb.reverb.wetLevel = 0.0f;
    reverb.reverb.dryLevel = 0.5f;
    const AudioEffectHandle effects[] = {AddEffect(mixer, delay, allocator),
                                         AddEffect(mixer, reverb, allocator)};
    const AudioBusLink link =
        LinkWith(bus, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(effects, 2));
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
    (void)PlayRouted(rig, RegisterMono(mixer, signals.alternating), bus);
    const Array<float> output = Render(rig, 3, allocator);
    const Array<float> delayed = DirectEffect(delay, signals.alternating, 3, allocator);
    bool half = true;
    for (uint32 frame = 0; frame < 3 * Block; ++frame) {
        half = half && Near(Sample(rig, output, frame), 0.5f * delayed[frame]);
    }

    CHECK(half);
}

// wet(3.47.6절): 체인이 있으면 효과 출력에 wet이 걸리고(리버브 wet 0·dry 1 = 항등 → 출력 × wet),
// 체인이 없으면 걸리지 않는다(3.45.3절 회귀).
TEST(Audio_MixerEffect_WetOnlyWithChain) {
    SystemAllocator allocator;
    const Signals signals;
    for (const bool withChain : {true, false}) {
        OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
        AudioMixer& mixer = rig.Mixer();
        const AudioBusHandle bus = AcquireBusOrDie(mixer);
        AudioEffectParams identity = MakeAudioEffectParams(AudioEffectKind::Reverb);
        identity.reverb.wetLevel = 0.0f;
        identity.reverb.dryLevel = 1.0f;
        const AudioEffectHandle effect = AddEffect(mixer, identity, allocator);
        AudioBusLink link = LinkWith(bus, AudioMixer::MasterBus(),
                                     withChain ? Span<const AudioEffectHandle>(&effect, 1)
                                               : Span<const AudioEffectHandle>{});
        link.initialParams.wetGain = 0.5f;
        REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
        (void)PlayRouted(rig, RegisterMono(mixer, signals.ones), bus);
        const Array<float> output = Render(rig, 1, allocator);
        CHECK(Near(Sample(rig, output, 100), DirectGain * (withChain ? 0.5f : 1.0f)));
    }
}

// 다운믹스(3.47.6절): 효과가 stereo를 원하면 mono 버스 입력을 양쪽 0.5로 바꿔 넘긴다(앞 probe가
// 받은 버스 입력과 뒤 probe가 받은 stereo를 비교). 믹서 출력 배치가 지금 mono·stereo뿐이라 6·8채널
// AC-3 행렬 경로는 surround 배치(AU9)와 함께 시험한다.
TEST(Audio_MixerEffect_DownmixToStereo) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(ChannelLayout::Mono), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioBusHandle bus = AcquireBusOrDie(mixer);
    AudioEffectHandle handles[2];
    ProbeEffect* all = AddProbe(mixer, false, 0.0f, 0, handles[0], allocator);
    ProbeEffect* stereo = AddProbe(mixer, false, 0.0f, 2, handles[1], allocator);
    const AudioBusLink link =
        LinkWith(bus, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(handles, 2));
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
    (void)PlayRouted(rig, RegisterMono(mixer, signals.ones), bus);
    (void)Render(rig, 1, allocator);
    REQUIRE(stereo->capturedChannels == 2 && all->capturedChannels == 1);
    CHECK(all->captured[0] != 0.0f);
    CHECK(stereo->captured[0] == all->captured[0] * 0.5f &&
          stereo->captured[1] == all->captured[0] * 0.5f);
}

// 교차 페이드(3.47.6절): 새 체인은 fade frame 동안 0 → 1, 옛 체인 1 → 0이고 그 사이 출력은 두 체인
// 출력의 블록 ramp 합이다. 기본 체인 없이 재정의만 fade-in이면 모자란 만큼 입력이 섞인다.
TEST(Audio_MixerEffect_ChainCrossfade) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioBusHandle bus = AcquireBusOrDie(mixer);
    AudioEffectHandle base;
    AudioEffectHandle overlay;
    // 믹서 출력은 ±1로 잘리므로 합이 1을 넘지 않는 상수를 쓴다.
    constexpr float BaseValue = 0.25f;
    constexpr float OverlayValue = 0.5f;
    (void)AddProbe(mixer, true, BaseValue, 0, base, allocator);
    (void)AddProbe(mixer, true, OverlayValue, 0, overlay, allocator);
    AudioBusLink link =
        LinkWith(bus, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&base, 1));
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
    (void)PlayRouted(rig, RegisterMono(mixer, signals.ones), bus);
    Array<float> output = Render(rig, 1, allocator);
    CHECK(Near(Sample(rig, output, 10), BaseValue));
    // 재정의: 기본 체인 → 0, 새 체인 → 1, 512 frame(두 블록).
    constexpr uint32 Fade = 2 * Block;
    link.effects.chainCount = 2;
    link.effects.chains[0].fadeTarget = 0.0f;
    link.effects.chains[0].fadeFrames = Fade;
    link.effects.chains[1].id = 2;
    link.effects.chains[1].effectCount = 1;
    link.effects.chains[1].effects[0] = overlay;
    link.effects.chains[1].fadeTarget = 1.0f;
    link.effects.chains[1].fadeFrames = Fade;
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
    output = Render(rig, 3, allocator);
    bool blended = true;
    for (const uint32 frame : {0u, 100u, 255u, 256u, 400u}) {
        const uint32 blockStart = frame < Block ? 0 : Block;
        const float startOverlay = static_cast<float>(blockStart) / Fade;
        const float endOverlay = static_cast<float>(blockStart + Block) / Fade;
        const float alpha = static_cast<float>(frame - blockStart) / Block;
        const float overlayGain = startOverlay + (endOverlay - startOverlay) * alpha;
        blended = blended && Near(Sample(rig, output, frame),
                                  OverlayValue * overlayGain + BaseValue * (1.0f - overlayGain));
    }

    CHECK(blended);
    CHECK(Near(Sample(rig, output, 2 * Block + 10), OverlayValue));

    // 기본 체인 없는 재정의 fade-in: 입력(0.5)이 1 − fade만큼 섞인다.
    OfflineAudioRender alone = MakeRig(ConfigOf(), allocator);
    AudioMixer& second = alone.Mixer();
    const AudioBusHandle plain = AcquireBusOrDie(second);
    AudioEffectHandle only;
    constexpr float OnlyValue = 0.8f;
    (void)AddProbe(second, true, OnlyValue, 0, only, allocator);
    AudioBusLink fading =
        LinkWith(plain, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&only, 1));
    fading.effects.chains[0].fadeFrames = Fade;
    REQUIRE(second.PublishBusPlan(Span<const AudioBusLink>(&fading, 1)));
    (void)PlayRouted(alone, RegisterMono(second, signals.ones), plain);
    output = Render(alone, 1, allocator);
    const float gain = 0.5f * (100.0f / Block);
    CHECK(Near(Sample(alone, output, 100), OnlyValue * gain + DirectGain * (1.0f - gain)));
}

// key 버스(3.47.6절): key 버스의 이번 블록 출력이 dynamics 이득을 정한다. key 버스가 사용 버스보다
// 얕아도(깊이 순서와 반대) 위상 정렬로 먼저 처리돼 첫 블록부터 줄어든다.
TEST(Audio_MixerEffect_KeyBusSameBlock) {
    SystemAllocator allocator;
    const Signals signals;
    // keyed가 참이면 사용 버스 dynamics의 key가 key 버스다. 출력 = key 버스(0.5) + 사용 버스.
    const auto render = [&](bool keyed) noexcept {
        OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
        AudioMixer& mixer = rig.Mixer();
        const AudioBusHandle key = AcquireBusOrDie(mixer);
        const AudioBusHandle parent = AcquireBusOrDie(mixer);
        const AudioBusHandle user = AcquireBusOrDie(mixer);
        AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Dynamics);
        params.dynamics.settings.thresholdDb = -20.0f;
        params.dynamics.settings.ratio = 10.0f;
        params.dynamics.settings.lookaheadMs = 0.0f;
        params.dynamics.settings.attackMs = 1.0f;
        const AudioEffectHandle dynamics = AddEffect(mixer, params, allocator);
        AudioBusLink links[3];
        links[0] = LinkWith(user, parent, Span<const AudioEffectHandle>(&dynamics, 1));
        if (keyed) {
            links[0].effects.chains[0].keys[0] = key;
        }

        links[1] = LinkWith(parent, AudioMixer::MasterBus(), {});
        links[2] = LinkWith(key, AudioMixer::MasterBus(), {});
        if (!mixer.PublishBusPlan(Span<const AudioBusLink>(links, 3))) {
            platform::Fatal("Audio effect chain test key plan was rejected");
        }

        (void)PlayRouted(rig, RegisterMono(mixer, signals.ones), user, true, 0.05f);
        (void)PlayRouted(rig, RegisterMono(mixer, signals.ones), key, true, 1.0f);
        const Array<float> output = Render(rig, 1, allocator);
        // 자기 자신을 key로 쓰면 InvalidArgument다.
        AudioBusLink selfKey = links[0];
        selfKey.parent = AudioMixer::MasterBus();
        selfKey.effects.chains[0].keys[0] = user;
        CHECK(mixer.PublishBusPlan(Span<const AudioBusLink>(&selfKey, 1)).Error() ==
              ErrorCode::InvalidArgument);
        return Sample(rig, output, Block - 1);
    };

    // 사용 버스 입력 0.025(−32 dB)는 자기 key로는 줄지 않는다(knee 아래). 큰 key 버스(0.5)가 같은
    // 블록에서 줄인다.
    const float plain = render(false);
    const float keyed = render(true);
    CHECK(Near(plain, DirectGain + 0.025f));
    CHECK(keyed < DirectGain + 0.015f);
}

// plan 규칙(3.47.6절): key 순환·plan에 없는 key·dynamics 아닌 효과의 key·효과 중복·fade 범위 밖·
// 체인 수 초과는 InvalidArgument, 낡은 효과는 StaleHandle이다.
TEST(Audio_MixerEffect_PlanRules) {
    SystemAllocator allocator;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioBusHandle first = AcquireBusOrDie(mixer);
    const AudioBusHandle second = AcquireBusOrDie(mixer);
    const AudioBusHandle outside = AcquireBusOrDie(mixer);
    const AudioEffectHandle dynamicsA =
        AddEffect(mixer, MakeAudioEffectParams(AudioEffectKind::Dynamics), allocator);
    const AudioEffectHandle eq =
        AddEffect(mixer, MakeAudioEffectParams(AudioEffectKind::Eq), allocator);
    const auto rejected = [&](Span<const AudioBusLink> links, ErrorCode expected) noexcept {
        return mixer.PublishBusPlan(links).Error() == expected;
    };

    // second가 first의 자식(second → first)이고 first가 key second를 쓰면(second → first) 문제없다.
    // second가 first의 자식이면서 key first를 쓰면(first → second) 순환이다.
    AudioBusLink fine[2];
    fine[0] =
        LinkWith(first, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&dynamicsA, 1));
    fine[0].effects.chains[0].keys[0] = second;
    fine[1] = LinkWith(second, first, {});
    CHECK(mixer.PublishBusPlan(Span<const AudioBusLink>(fine, 2)));
    AudioBusLink loop[2];
    loop[0] = LinkWith(second, first, Span<const AudioEffectHandle>(&dynamicsA, 1));
    loop[0].effects.chains[0].keys[0] = first;
    loop[1] = LinkWith(first, AudioMixer::MasterBus(), {});
    CHECK(rejected(Span<const AudioBusLink>(loop, 2), ErrorCode::InvalidArgument));
    AudioBusLink missing =
        LinkWith(first, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&dynamicsA, 1));
    missing.effects.chains[0].keys[0] = outside;
    CHECK(rejected(Span<const AudioBusLink>(&missing, 1), ErrorCode::InvalidArgument));
    AudioBusLink notDynamics[2];
    notDynamics[0] =
        LinkWith(first, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&eq, 1));
    notDynamics[0].effects.chains[0].keys[0] = second;
    notDynamics[1] = LinkWith(second, AudioMixer::MasterBus(), {});
    CHECK(rejected(Span<const AudioBusLink>(notDynamics, 2), ErrorCode::InvalidArgument));
    const AudioBusLink twice[] = {
        LinkWith(first, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&eq, 1)),
        LinkWith(second, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&eq, 1))};
    CHECK(rejected(Span<const AudioBusLink>(twice, 2), ErrorCode::InvalidArgument));
    AudioBusLink loudFade =
        LinkWith(first, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&eq, 1));
    loudFade.effects.chains[0].fadeTarget = 1.5f;
    CHECK(rejected(Span<const AudioBusLink>(&loudFade, 1), ErrorCode::InvalidArgument));
    AudioBusLink sameId =
        LinkWith(first, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&eq, 1));
    sameId.effects.chainCount = 2;
    sameId.effects.chains[1].id = sameId.effects.chains[0].id;
    CHECK(rejected(Span<const AudioBusLink>(&sameId, 1), ErrorCode::InvalidArgument));
    AudioBusLink many = LinkWith(first, AudioMixer::MasterBus(), {});
    many.effects.chainCount = MaxBusEffectChains + 1;
    CHECK(rejected(Span<const AudioBusLink>(&many, 1), ErrorCode::InvalidArgument));
    const AudioEffectHandle stale{eq.index, eq.generation + 1};
    const AudioBusLink staleLink =
        LinkWith(first, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&stale, 1));
    CHECK(rejected(Span<const AudioBusLink>(&staleLink, 1), ErrorCode::StaleHandle));
}

// 자동 비활성(3.47.6절): 입력이 끊긴 효과 버스는 꼬리(delay)를 계속 내고, 출력이 1e−8 이하로
// autoDisableFrames 지나면 건너뛰며 꼬리 표지가 참이 된다. 입력이 다시 오면 그 블록부터 처리한다.
// autoDisable 거짓이면 건너뛰지 않지만 꼬리 표지는 같다.
TEST(Audio_MixerEffect_AutoDisableAndTail) {
    SystemAllocator allocator;
    const Signals signals;
    for (const bool autoDisable : {true, false}) {
        OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
        AudioMixer& mixer = rig.Mixer();
        const AudioBusHandle bus = AcquireBusOrDie(mixer);
        AudioEffectParams delay = MakeAudioEffectParams(AudioEffectKind::Delay);
        delay.delay.delayMs = 2.0f;
        const AudioEffectHandle effect = AddEffect(mixer, delay, allocator);
        AudioBusLink link =
            LinkWith(bus, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&effect, 1));
        link.effects.autoDisable = autoDisable;
        link.effects.autoDisableFrames = 2 * Block;
        REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
        const AudioClipId clip = RegisterMono(mixer, signals.ones, ShortClipFrames);
        (void)PlayRouted(rig, clip, bus, false);
        Array<float> output = Render(rig, 3, allocator);
        // 짧은 clip(2 블록)이 끝난 세 번째 블록 앞부분은 delay 꼬리다(2 ms = 96 frame).
        CHECK(Sample(rig, output, 2 * Block + 10) != 0.0f);
        CHECK(!mixer.IsBusTailSilent(bus));
        output = Render(rig, 3, allocator);
        const uint64 processedBefore = mixer.Counters().effectsProcessed;
        output = Render(rig, 1, allocator);
        CHECK(mixer.IsBusTailSilent(bus));
        CHECK(mixer.Counters().disabledBuses == (autoDisable ? 1u : 0u));
        // 비활성 블록에서는 효과가 돌지 않는다.
        CHECK(mixer.Counters().effectsProcessed == processedBefore + (autoDisable ? 0u : 1u));
        (void)PlayRouted(rig, clip, bus, false);
        output = Render(rig, 1, allocator);
        CHECK(mixer.Counters().disabledBuses == 0);
        CHECK(!mixer.IsBusTailSilent(bus));
    }
}

// 무할당(3.47.6절): 효과 plan 게시·효과 값 게시·블록 처리가 믹서 allocator로 할당하지 않는다.
TEST(Audio_MixerEffect_RenderDoesNotAllocate) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioBusHandle bus = AcquireBusOrDie(mixer);
    AudioEffectParams reverb = MakeAudioEffectParams(AudioEffectKind::Reverb);
    const AudioEffectHandle effects[] = {
        AddEffect(mixer, MakeAudioEffectParams(AudioEffectKind::Eq), system),
        AddEffect(mixer, reverb, system)};
    const AudioBusLink link =
        LinkWith(bus, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(effects, 2));
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
    (void)PlayRouted(rig, RegisterMono(mixer, signals.alternating), bus);
    const uint64 before = allocator.Attempts();
    (void)Render(rig, 2, system);
    reverb.reverb.wetLevel = 0.7f;
    REQUIRE(mixer.PublishEffectParams(effects[1], reverb));
    AudioBusLink faded = link;
    faded.effects.chains[0].fadeTarget = 0.5f;
    faded.effects.chains[0].fadeFrames = Block;
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&faded, 1)));
    (void)Render(rig, 2, system);
    CHECK(allocator.Attempts() == before);
}

// 효과 값 게시(리뷰 반영): 게시한 값은 다음 블록부터 쓰인다(리버브 wet 0·dry 1 → dry 0.5).
TEST(Audio_MixerEffect_PublishedParamsNextBlock) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioBusHandle bus = AcquireBusOrDie(mixer);
    AudioEffectParams identity = MakeAudioEffectParams(AudioEffectKind::Reverb);
    identity.reverb.wetLevel = 0.0f;
    identity.reverb.dryLevel = 1.0f;
    const AudioEffectHandle effect = AddEffect(mixer, identity, allocator);
    const AudioBusLink link =
        LinkWith(bus, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&effect, 1));
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
    (void)PlayRouted(rig, RegisterMono(mixer, signals.ones), bus);
    Array<float> output = Render(rig, 1, allocator);
    CHECK(Near(Sample(rig, output, 100), DirectGain));
    identity.reverb.dryLevel = 0.5f;
    REQUIRE(mixer.PublishEffectParams(effect, identity));
    output = Render(rig, 1, allocator);
    CHECK(Near(Sample(rig, output, 100), DirectGain * 0.5f));
}

// Master 효과·꺼진 key(리뷰 반영): Master 체인(masterEffects)이 출력에 걸리고, key 버스에 입력이
// 없으면 key는 0이라 줄이지 않는다.
TEST(Audio_MixerEffect_MasterChainAndIdleKey) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioBusHandle user = AcquireBusOrDie(mixer);
    const AudioBusHandle key = AcquireBusOrDie(mixer);
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Dynamics);
    params.dynamics.settings.thresholdDb = -20.0f;
    params.dynamics.settings.ratio = 10.0f;
    params.dynamics.settings.lookaheadMs = 0.0f;
    const AudioEffectHandle dynamics = AddEffect(mixer, params, allocator);
    AudioEffectHandle half;
    (void)AddProbe(mixer, false, 0.0f, 0, half, allocator);
    AudioBusLink links[2];
    links[0] = LinkWith(user, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&dynamics, 1));
    links[0].effects.chains[0].keys[0] = key;
    links[1] = LinkWith(key, AudioMixer::MasterBus(), {});
    // Master 체인: 통과 probe를 fade 0.5로 둔다 — 효과 출력 0.5 + 모자란 입력 0.5 = 입력 그대로.
    AudioBusEffects master;
    master.chainCount = 1;
    master.chains[0].id = 7;
    master.chains[0].effectCount = 1;
    master.chains[0].effects[0] = half;
    master.chains[0].fadeTarget = 0.5f;
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(links, 2), master));
    (void)PlayRouted(rig, RegisterMono(mixer, signals.ones), user, true, 0.05f);
    const Array<float> output = Render(rig, 1, allocator);
    CHECK(Near(Sample(rig, output, Block - 1), 0.025f));
    CHECK(mixer.Counters().activeEffects == 2);
    CHECK(mixer.Counters().effectsProcessed == 2);
}

// fade 잇기(리뷰 반영): ramp 도중 같은 id의 목표를 바꾸면 지금 값에서 새 목표로 간다.
TEST(Audio_MixerEffect_FadeRetargetContinues) {
    SystemAllocator allocator;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioBusHandle bus = AcquireBusOrDie(mixer);
    AudioEffectHandle probe;
    constexpr float Value = 0.5f;
    (void)AddProbe(mixer, true, Value, 0, probe, allocator);
    AudioBusLink link =
        LinkWith(bus, AudioMixer::MasterBus(), Span<const AudioEffectHandle>(&probe, 1));
    link.effects.autoDisable = false;
    link.effects.chains[0].fadeFrames = 2 * Block;
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
    Array<float> output = Render(rig, 1, allocator);
    // 입력이 없어(0) 출력 = 0.5 × fade(0 → 0.5).
    CHECK(Near(Sample(rig, output, 128), Value * 0.25f));
    link.effects.chains[0].fadeTarget = 0.0f;
    link.effects.chains[0].fadeFrames = Block;
    REQUIRE(mixer.PublishBusPlan(Span<const AudioBusLink>(&link, 1)));
    output = Render(rig, 1, allocator);
    CHECK(Near(Sample(rig, output, 0), Value * 0.5f));
    CHECK(Near(Sample(rig, output, 128), Value * 0.25f));
}

} // namespace audio_mixer_effect_tests_file
