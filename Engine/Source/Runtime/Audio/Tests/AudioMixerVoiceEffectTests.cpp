#include <Audio/AudioEffect.h>
#include <Audio/AudioStreamRing.h>
#include <Audio/OfflineAudioRender.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AU17a voice마다 거는 효과 시험이다(Docs/Design/AudioSystem 3.72.2·3.72.6절): 바깥에서 돌린 효과와
// 같음, 칸과 묶음 규칙, 블록·조각과 상관없음, bypass, 꼬리·정지·일시정지·상한. mono Direct 패닝은
// 양쪽 0.5다. delay 효과는 늦춘 소리만 낸다.
using namespace rocks;
namespace audio_mixer_voice_effect_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Block = 256;
constexpr uint32 ClipFrames = 8192;
constexpr uint32 ShortFrames = 512;
constexpr uint32 DelayFrames = 9600;
constexpr float DelayMs = 200.0f;
constexpr uint32 HoldFrames = DelayFrames + 1;
constexpr float DirectGain = 0.5f;
constexpr float Tolerance = 1.0e-5f;
// 512 frame에 걸쳐 1을 0으로 내릴 때 이웃한 표본의 차이보다 조금 큰 값이다.
constexpr float ClickLimit = 0.004f;

struct Signals {
    Signals() noexcept {
        for (uint32 frame = 0; frame < ClipFrames; ++frame) {
            ones[frame] = 1.0f;
            varied[frame] = static_cast<float>((frame * 37) % 101) / 101.0f - 0.5f;
        }
    }

    float ones[ClipFrames];
    float varied[ClipFrames];
};

AudioMixerConfig ConfigOf(uint32 block = Block) noexcept {
    AudioMixerConfig config;
    config.blockFrames = block;
    config.masterLimiterEnabled = false;
    config.maxVoices = 4;
    config.maxClips = 4;
    config.maxEffects = 2;
    config.maxVoiceEffects = 3;
    return config;
}

OfflineAudioRender MakeRig(const AudioMixerConfig& config, Allocator& allocator) noexcept {
    auto created = OfflineAudioRender::TryCreate(config, allocator);
    if (!created) {
        platform::Fatal("Voice effect test configuration was rejected");
    }

    return Move(created.Value());
}

AudioClipId Register(AudioMixer& mixer, const float* samples, uint32 frames = ClipFrames,
                     uint32 channels = 1) noexcept {
    AudioClipDesc desc;
    for (uint32 channel = 0; channel < channels; ++channel) {
        desc.channels[channel] = samples;
    }

    desc.channelCount = channels;
    desc.frameCount = frames;
    desc.sampleRate = DefaultMixSampleRate;
    auto registered = mixer.RegisterClip(desc);
    if (!registered) {
        platform::Fatal("Voice effect test clip was rejected");
    }

    return registered.Value();
}

UniquePtr<AudioEffect> MakeEffect(const AudioEffectParams& params, Allocator& allocator,
                                  uint32 channels = 1) noexcept {
    auto created =
        CreateAudioEffect(params, DefaultMixSampleRate, channels, MaxBlockFrames, allocator);
    if (!created) {
        platform::Fatal("Voice effect test effect was rejected");
    }

    return Move(created.Value());
}

AudioEffectParams DelayParams() noexcept {
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Delay);
    params.delay.maximumDelayMs = DelayMs;
    params.delay.delayMs = DelayMs;
    return params;
}

AudioEffectParams EqParams(float gainDb = 12.0f) noexcept {
    AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Eq);
    params.eq.bandCount = 1;
    params.eq.bands[0] = {true, 1000.0f, 1.0f, gainDb};
    return params;
}

AudioEffectHandle Add(AudioMixer& mixer, const AudioEffectParams& params, Allocator& allocator,
                      uint32 channels = 1) noexcept {
    auto added = mixer.AcquireVoiceEffect(MakeEffect(params, allocator, channels));
    if (!added) {
        platform::Fatal("Voice effect test slot was not acquired");
    }

    return added.Value();
}

AudioVoiceEffects Chain(AudioEffectHandle effect, bool playTails) noexcept {
    AudioVoiceEffects effects;
    effects.count = 1;
    effects.effects[0] = effect;
    effects.playTails = playTails;
    return effects;
}

Result<AudioRtCommand> Prepare(AudioMixer& mixer, AudioVoiceHandle voice, AudioClipId clip,
                               const AudioVoiceEffects& effects, bool loop = false,
                               const AudioVoiceParams& params = AudioVoiceParams{}) noexcept {
    return mixer.PreparePlay(voice, clip, 0, loop, params, AudioMixer::MasterRoute(),
                             AudioVoiceSpatialization{}, effects);
}

AudioVoiceHandle AcquireOrDie(AudioMixer& mixer) noexcept {
    auto voice = mixer.AcquireVoice();
    if (!voice) {
        platform::Fatal("Voice effect test voice was not acquired");
    }

    return voice.Value();
}

AudioVoiceHandle Play(OfflineAudioRender& rig, AudioClipId clip, const AudioVoiceEffects& effects,
                      bool loop = false,
                      const AudioVoiceParams& params = AudioVoiceParams{}) noexcept {
    const AudioVoiceHandle voice = AcquireOrDie(rig.Mixer());
    auto play = Prepare(rig.Mixer(), voice, clip, effects, loop, params);
    if (!play || !rig.Submit(play.Value())) {
        platform::Fatal("Voice effect test play was rejected");
    }

    return voice;
}

// frames frame을 렌더해 왼쪽 채널을 out 뒤에 붙인다(색인 = mix frame).
void Render(OfflineAudioRender& rig, uint32 frames, Array<float>& out,
            uint32 block = Block) noexcept {
    float samples[MaxMixBlockFrames * 2] = {};
    for (uint32 done = 0; done < frames; done += block) {
        REQUIRE(rig.Render(Span<float>(samples, static_cast<usize>(block) * 2), 1));
        for (uint32 frame = 0; frame < block; ++frame) {
            REQUIRE(out.TryPushBack(samples[frame * 2]));
        }
    }
}

AudioVoiceStatus StatusOf(const AudioMixer& mixer, AudioVoiceHandle voice) noexcept {
    auto status = mixer.QueryVoice(voice);
    if (!status) {
        platform::Fatal("Voice effect test query failed");
    }

    return status.Value();
}

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

// [begin, end)에서 이웃한 표본 차이의 최댓값이다.
float LargestStep(const Array<float>& samples, usize begin, usize end) noexcept {
    float largest = 0.0f;
    for (usize frame = begin + 1; frame < end; ++frame) {
        const float step = math::Abs(samples[frame] - samples[frame - 1]);
        largest = step > largest ? step : largest;
    }

    return largest;
}

} // namespace

// 믹서가 돌린 EQ는 같은 효과를 바깥에서 돌린 것과 같다. 효과가 모두 꺼져 있으면 원본 그대로다.
TEST(Audio_MixerVoiceEffect_MatchesDirectEffect) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioClipId clip = Register(mixer, signals.varied);
    (void)Play(rig, clip, Chain(Add(mixer, EqParams(), allocator), false));
    Array<float> mixed(allocator);
    Render(rig, 2048, mixed);

    UniquePtr<AudioEffect> direct = MakeEffect(EqParams(), allocator);
    float expected[2048] = {};
    PlanarConstView input;
    input.channelCount = 1;
    input.frameCount = Block;
    PlanarView output;
    output.channelCount = 1;
    output.frameCount = Block;
    for (uint32 frame = 0; frame < 2048; frame += Block) {
        input.channels[0] = signals.varied + frame;
        output.channels[0] = expected + frame;
        direct->Process(input, nullptr, output);
    }

    bool changed = false;
    for (uint32 frame = 0; frame < 2048; ++frame) {
        CHECK(Near(mixed[frame], expected[frame] * DirectGain));
        changed = changed || !Near(mixed[frame], signals.varied[frame] * DirectGain);
    }

    CHECK(changed);

    OfflineAudioRender plain = MakeRig(ConfigOf(), allocator);
    AudioVoiceEffects bypassed = Chain(Add(plain.Mixer(), EqParams(), allocator), false);
    bypassed.bypassMask = 1;
    (void)Play(plain, Register(plain.Mixer(), signals.varied), bypassed);
    Array<float> untouched(allocator);
    Render(plain, 2048, untouched);
    for (uint32 frame = 0; frame < 2048; ++frame) {
        CHECK(untouched[frame] == signals.varied[frame] * DirectGain);
    }

    CHECK(plain.Mixer().Counters().effectsProcessed == 0);
}

// 칸과 묶음의 거부 규칙과 수명이다.
TEST(Audio_MixerVoiceEffect_SlotAndBindingRules) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioClipId mono = Register(mixer, signals.ones, ShortFrames);
    const AudioClipId stereo = Register(mixer, signals.ones, ShortFrames, 2);
    CHECK(mixer.AcquireVoiceEffect(UniquePtr<AudioEffect>()).Error() == ErrorCode::InvalidArgument);
    CHECK(mixer.AcquireVoiceEffect(MakeEffect(EqParams(), allocator, 4)).Error() ==
          ErrorCode::InvalidArgument);

    const AudioEffectHandle first = Add(mixer, EqParams(), allocator);
    const AudioEffectHandle second = Add(mixer, EqParams(), allocator);
    // 채널이 출력과 같아도 버스에는 쓸 수 없다.
    const AudioEffectHandle wide = Add(mixer, EqParams(), allocator, 2);
    CHECK(mixer.AcquireVoiceEffect(MakeEffect(EqParams(), allocator)).Error() ==
          ErrorCode::CapacityExceeded);
    // voice 칸이 다 차도 버스 효과는 만들 수 있다.
    auto bus = mixer.AcquireEffect(MakeEffect(EqParams(), allocator, 2));
    REQUIRE(bus);

    AudioBusEffects master;
    master.chainCount = 1;
    master.chains[0].id = 1;
    master.chains[0].effectCount = 1;
    master.chains[0].effects[0] = wide;
    CHECK(mixer.PublishBusPlan(Span<const AudioBusLink>(), master).Error() ==
          ErrorCode::InvalidArgument);

    const AudioVoiceHandle voice = AcquireOrDie(mixer);
    CHECK(Prepare(mixer, voice, stereo, Chain(first, false)).Error() == ErrorCode::InvalidArgument);
    CHECK(Prepare(mixer, voice, mono, Chain(bus.Value(), false)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(Prepare(mixer, voice, mono, Chain({first.index, first.generation + 1}, false)).Error() ==
          ErrorCode::StaleHandle);
    AudioVoiceEffects twice = Chain(first, false);
    twice.count = 2;
    twice.effects[1] = first;
    CHECK(Prepare(mixer, voice, mono, twice).Error() == ErrorCode::InvalidArgument);
    twice.count = MaxVoiceEffects + 1;
    CHECK(Prepare(mixer, voice, mono, twice).Error() == ErrorCode::InvalidArgument);

    // 거부된 Play는 아무것도 묶지 않는다.
    auto play = Prepare(mixer, voice, mono, Chain(first, false));
    REQUIRE(play);
    CHECK(mixer.ReleaseEffect(first).Error() == ErrorCode::Busy);
    const AudioVoiceHandle other = AcquireOrDie(mixer);
    CHECK(Prepare(mixer, other, mono, Chain(first, false)).Error() == ErrorCode::InvalidArgument);
    REQUIRE(Prepare(mixer, other, mono, Chain(second, false)));
    REQUIRE(mixer.AbandonPreparedPlay(other));
    CHECK(mixer.ReleaseEffect(second));

    REQUIRE(rig.Submit(play.Value()));
    Array<float> out(allocator);
    Render(rig, 2048, out);
    AudioVoiceTerminal finished[4];
    CHECK(mixer.CollectFinished(Span<AudioVoiceTerminal>(finished, 4)) == 1);
    CHECK(mixer.ReleaseEffect(first).Error() == ErrorCode::Busy);
    REQUIRE(mixer.ReleaseVoice(voice));
    CHECK(mixer.ReleaseEffect(first));
}

// 블록 길이와, 다른 voice의 명령이 블록을 나누는 것과 상관없이 같은 소리가 같은 frame에 끝난다.
TEST(Audio_MixerVoiceEffect_IndependentOfChunks) {
    SystemAllocator allocator;
    const Signals signals;
    Array<float> reference(allocator);
    uint64 end = 0;
    for (uint32 pass = 0; pass < 3; ++pass) {
        const uint32 block = pass == 1 ? 64u : Block;
        OfflineAudioRender rig = MakeRig(ConfigOf(block), allocator);
        AudioMixer& mixer = rig.Mixer();
        AudioVoiceEffects effects = Chain(Add(mixer, EqParams(), allocator), true);
        effects.count = 2;
        effects.effects[1] = Add(mixer, DelayParams(), allocator);
        AudioVoiceParams params;
        params.pitch = 1.3f;
        const AudioVoiceHandle voice =
            Play(rig, Register(mixer, signals.varied, 3001), effects, false, params);
        if (pass == 2) {
            // 소리 없는 voice의 명령으로 블록을 나눈다.
            AudioVoiceParams silent;
            silent.gain = 0.0f;
            const AudioVoiceHandle quiet =
                Play(rig, Register(mixer, signals.ones), AudioVoiceEffects{}, true, silent);
            for (uint64 frame = 37; frame < 24000; frame += 411) {
                auto command = mixer.MakeSetParams(quiet, frame, silent, 0);
                REQUIRE(command);
                REQUIRE(rig.Submit(command.Value()));
            }
        }

        Array<float> out(allocator);
        Render(rig, 30720, out, block);
        const AudioVoiceStatus status = StatusOf(mixer, voice);
        CHECK(status.state == AudioVoiceState::Finished);
        CHECK(status.endReason == AudioVoiceEndReason::NaturalEnd);
        if (pass == 0) {
            reference = Move(out);
            end = status.endMixFrame;
            continue;
        }

        CHECK(status.endMixFrame == end);
        for (usize frame = 0; frame < reference.Size(); ++frame) {
            CHECK(Near(out[frame], reference[frame]));
        }
    }
}

// 원본이 끝난 뒤 메아리가 정해진 frame에 나오고, 메아리보다 긴 틈이 지나면 끝난다.
TEST(Audio_MixerVoiceEffect_TailPlaysAfterSource) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioVoiceHandle voice = Play(rig, Register(mixer, signals.ones, ShortFrames),
                                        Chain(Add(mixer, DelayParams(), allocator), true));
    Array<float> out(allocator);
    Render(rig, 256, out);
    CHECK(!StatusOf(mixer, voice).sourceEnded);
    Render(rig, 1024, out);
    CHECK(StatusOf(mixer, voice).sourceEnded);
    CHECK(StatusOf(mixer, voice).state == AudioVoiceState::Playing);
    Render(rig, 24576, out);
    for (uint32 frame = 0; frame < out.Size(); ++frame) {
        const bool echo = frame >= DelayFrames && frame < DelayFrames + ShortFrames;
        CHECK(Near(out[frame], echo ? DirectGain : 0.0f));
    }

    const AudioVoiceStatus status = StatusOf(mixer, voice);
    CHECK(status.state == AudioVoiceState::Finished);
    CHECK(status.endReason == AudioVoiceEndReason::NaturalEnd);
    CHECK(status.endMixFrame == DelayFrames + ShortFrames + HoldFrames);
}

// 꼬리를 내지 않는 voice는 원본이 끝나면 512 frame 동안 줄이고 끝난다.
TEST(Audio_MixerVoiceEffect_NoTailFadesOut) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    AudioEffectParams delay = DelayParams();
    delay.delay.delayMs = 100.0f;
    const AudioVoiceHandle voice = Play(rig, Register(mixer, signals.ones, ClipFrames),
                                        Chain(Add(mixer, delay, allocator), false));
    Array<float> out(allocator);
    Render(rig, 9728, out);
    CHECK(Near(out[ClipFrames - 1], DirectGain));
    CHECK(LargestStep(out, 4900, out.Size()) < ClickLimit);
    const AudioVoiceStatus status = StatusOf(mixer, voice);
    CHECK(status.state == AudioVoiceState::Finished);
    CHECK(status.endReason == AudioVoiceEndReason::NaturalEnd);
    CHECK(status.endMixFrame == ClipFrames + DefaultStopFadeFrames);
}

// 꼬리를 남기는 정지는 원본만 끝내고(fade 0도), 자르는 정지는 fade 길이에 끝낸다. 꼬리를 남기는
// 정지 뒤에 온 자르는 정지는 fade가 더 짧지 않아도 듣는다. StopAll은 늘 자른다.
TEST(Audio_MixerVoiceEffect_StopKeepsOrCutsTail) {
    SystemAllocator allocator;
    const Signals signals;
    enum class Case : uint32 {
        Play,
        PlayAtOnce,
        Cut,
        CutAtOnce,
        PlayThenCut,
        PlayThenStopAll,
        Num
    };
    for (uint32 index = 0; index < static_cast<uint32>(Case::Num); ++index) {
        const Case kind = static_cast<Case>(index);
        OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
        AudioMixer& mixer = rig.Mixer();
        const AudioVoiceHandle voice =
            Play(rig, Register(mixer, signals.ones),
                 Chain(Add(mixer, DelayParams(), allocator), true), true);
        Array<float> out(allocator);
        Render(rig, 1024, out);
        const bool atOnce = kind == Case::PlayAtOnce || kind == Case::CutAtOnce;
        const bool cut = kind == Case::Cut || kind == Case::CutAtOnce;
        REQUIRE(mixer.RequestStop(voice, atOnce ? 0u : 512u,
                                  cut ? AudioStopTail::Cut : AudioStopTail::Play));
        Render(rig, 1024, out);
        if (kind == Case::PlayThenCut) {
            CHECK(StatusOf(mixer, voice).sourceEnded);
            REQUIRE(mixer.RequestStop(voice, 512, AudioStopTail::Cut));
        } else if (kind == Case::PlayThenStopAll) {
            mixer.StopAll(512);
        }

        Render(rig, 24576, out);
        const AudioVoiceStatus status = StatusOf(mixer, voice);
        CHECK(status.state == AudioVoiceState::Finished);
        CHECK(status.endReason == AudioVoiceEndReason::Stopped);
        const bool tail = kind == Case::Play || kind == Case::PlayAtOnce;
        CHECK(Near(out[DelayFrames + 512], tail ? DirectGain : 0.0f));
        const uint64 expected = kind == Case::PlayAtOnce        ? 1024 + DelayFrames + HoldFrames
                                : kind == Case::Cut             ? 1536
                                : kind == Case::CutAtOnce       ? 1024
                                : kind == Case::PlayThenCut     ? 2560
                                : kind == Case::PlayThenStopAll ? 2560
                                                                : status.endMixFrame;
        CHECK(status.endMixFrame == expected);
    }
}

// 꼬리까지 끝내는 중에 온 정지는 꼬리를 되살리지 않고, 더 짧은 fade만 받는다.
TEST(Audio_MixerVoiceEffect_CutIsNotUndone) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioVoiceHandle voice = Play(rig, Register(mixer, signals.ones),
                                        Chain(Add(mixer, DelayParams(), allocator), true), true);
    Array<float> out(allocator);
    Render(rig, 1024, out);
    mixer.StopAll(4096);
    Render(rig, 256, out);
    REQUIRE(mixer.RequestStop(voice, 128));
    Render(rig, 512, out);
    CHECK(StatusOf(mixer, voice).state == AudioVoiceState::Finished);
    CHECK(StatusOf(mixer, voice).endMixFrame == 1024 + 256 + 128);
}

// 꼬리를 남긴 정지의 짧은 fade를 나중에 자르는 정지가 물려받지 않는다. 꼬리만 날 때의 정지는 같은
// 길이를 다시 내도 꼬리를 줄여 끝낸다. 정지 fade 중의 StopAll도 자른다.
TEST(Audio_MixerVoiceEffect_LaterStopEndsTail) {
    SystemAllocator allocator;
    const Signals signals;
    for (uint32 pass = 0; pass < 3; ++pass) {
        OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
        AudioMixer& mixer = rig.Mixer();
        const AudioVoiceHandle voice =
            Play(rig, Register(mixer, signals.ones),
                 Chain(Add(mixer, DelayParams(), allocator), true), true);
        Array<float> out(allocator);
        Render(rig, 8192, out);
        REQUIRE(mixer.RequestStop(voice, pass == 0 ? 0u : pass == 1 ? 512u : 4096u));
        // 메아리가 나는 중이다.
        Render(rig, 2048, out);
        uint64 end = 10240 + 512;
        if (pass == 2) {
            mixer.StopAll(512);
        } else {
            REQUIRE(mixer.RequestStop(voice, 512,
                                      pass == 0 ? AudioStopTail::Cut : AudioStopTail::Play));
        }

        Render(rig, 2048, out);
        CHECK(Near(out[10239], DirectGain));
        CHECK(LargestStep(out, 10239, out.Size()) < ClickLimit);
        CHECK(StatusOf(mixer, voice).state == AudioVoiceState::Finished);
        CHECK(!StatusOf(mixer, voice).sourceEnded);
        CHECK(StatusOf(mixer, voice).endMixFrame == end);
    }
}

// 늦게 소리를 내는 효과가 섞여도 꼬리를 일찍 끊지 않는다: delay 뒤의 lookahead, 리버브의 긴 첫
// 반사.
TEST(Audio_MixerVoiceEffect_TailWaitsForLateEffects) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    AudioEffectParams dynamics = MakeAudioEffectParams(AudioEffectKind::Dynamics);
    dynamics.dynamics.settings.lookaheadMs = 50.0f;
    dynamics.dynamics.settings.thresholdDb = 0.0f;
    AudioVoiceEffects effects = Chain(Add(mixer, DelayParams(), allocator), true);
    effects.count = 2;
    effects.effects[1] = Add(mixer, dynamics, allocator);
    (void)Play(rig, Register(mixer, signals.ones, ShortFrames), effects);
    Array<float> out(allocator);
    Render(rig, 24576, out);
    CHECK(math::Abs(out[DelayFrames + 2400 + 100]) > 0.1f);

    OfflineAudioRender reverbRig = MakeRig(ConfigOf(), allocator);
    AudioEffectParams reverb = MakeAudioEffectParams(AudioEffectKind::Reverb);
    reverb.reverb.reflectionsDelay = MaxReverbReflectionsDelay;
    reverb.reverb.reflectionsGain = 1.0f;
    reverb.reverb.bypassEarlyReflections = false;
    reverb.reverb.bypassLateReflections = true;
    reverb.reverb.wetLevel = 1.0f;
    reverb.reverb.dryLevel = 0.0f;
    (void)Play(reverbRig, Register(reverbRig.Mixer(), signals.ones, ShortFrames, 2),
               Chain(Add(reverbRig.Mixer(), reverb, allocator, 2), true));
    Array<float> reflected(allocator);
    Render(reverbRig, 24576, reflected);
    float largest = 0.0f;
    for (usize frame = 14000; frame < reflected.Size(); ++frame) {
        largest = math::Max(largest, math::Abs(reflected[frame]));
    }

    CHECK(largest > 0.001f);
}

// 버린 Play에 낸 bypass는 다음 묶음에 걸리지 않고, 시작을 미룬 voice의 bypass는 섞지 않고 바로
// 쓴다.
TEST(Audio_MixerVoiceEffect_BypassBeforeStart) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioClipId clip = Register(mixer, signals.ones);
    const AudioVoiceEffects effects = Chain(Add(mixer, DelayParams(), allocator), false);
    const AudioVoiceHandle voice = AcquireOrDie(mixer);
    REQUIRE(Prepare(mixer, voice, clip, effects));
    REQUIRE(mixer.PublishVoiceEffectBypass(voice, 1));
    REQUIRE(mixer.AbandonPreparedPlay(voice));
    AudioVoiceParams paused;
    paused.paused = true;
    auto play = Prepare(mixer, voice, clip, effects, false, paused);
    REQUIRE(play);
    REQUIRE(rig.Submit(play.Value()));
    Array<float> out(allocator);
    Render(rig, 256, out);
    CHECK(mixer.Counters().effectsProcessed == 0);
    REQUIRE(mixer.PublishParams(voice, AudioVoiceParams{}));
    Render(rig, 256, out);
    CHECK(Near(out[300], 0.0f));
    CHECK(mixer.Counters().effectsProcessed > 0);

    const AudioVoiceHandle second =
        Play(rig, clip, Chain(Add(mixer, DelayParams(), allocator), false), false, paused);
    Render(rig, 256, out);
    REQUIRE(mixer.PublishVoiceEffectBypass(second, 1));
    Render(rig, 256, out);
    REQUIRE(mixer.PublishParams(second, AudioVoiceParams{}));
    Render(rig, 256, out);
    CHECK(out[1024] == DirectGain);
}

// 신호 버스의 PreEffect send는 효과 앞 소리를, PostEffect send는 효과 뒤 소리를 받는다.
TEST(Audio_MixerVoiceEffect_SignalSendStages) {
    SystemAllocator allocator;
    const Signals signals;
    for (uint32 pass = 0; pass < 2; ++pass) {
        OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
        AudioMixer& mixer = rig.Mixer();
        auto bus = mixer.AcquireSignalBus(1);
        REQUIRE(bus);
        AudioSignalClipDesc desc;
        desc.bus = bus.Value();
        desc.channelCount = 1;
        auto signalClip = mixer.RegisterSignalClip(desc);
        REQUIRE(signalClip);
        AudioVoiceRoute route = AudioMixer::MasterRoute();
        route.sends[0].level = 0.0f;
        route.signalSendCount = 1;
        route.signalSends[0].bus = bus.Value();
        route.signalSends[0].level = 1.0f;
        route.signalSends[0].stage =
            pass == 0 ? AudioSignalStage::PreEffect : AudioSignalStage::PostEffect;
        const AudioVoiceHandle source = AcquireOrDie(mixer);
        auto play = mixer.PreparePlay(source, Register(mixer, signals.ones), 0, true,
                                      AudioVoiceParams{}, route, AudioVoiceSpatialization{},
                                      Chain(Add(mixer, DelayParams(), allocator), false));
        REQUIRE(play);
        REQUIRE(rig.Submit(play.Value()));
        (void)Play(rig, signalClip.Value(), AudioVoiceEffects{}, true);
        Array<float> out(allocator);
        Render(rig, 12288, out);
        CHECK((math::Abs(out[1000]) > 0.01f) == (pass == 0));
        CHECK(math::Abs(out[12000]) > 0.01f);
    }
}

// 일시정지와 재개, 꼬리를 내지 않는 정지에서 딱 소리가 나지 않고, 여러 끝이 한 frame에 겹쳐도
// 끝난다.
TEST(Audio_MixerVoiceEffect_NoClicksAndCoincidingEnds) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    AudioEffectParams delay = DelayParams();
    delay.delay.delayMs = 10.0f;
    const AudioVoiceHandle voice =
        Play(rig, Register(mixer, signals.ones), Chain(Add(mixer, delay, allocator), false), true);
    Array<float> out(allocator);
    Render(rig, 1024, out);
    AudioVoiceParams paused;
    paused.paused = true;
    REQUIRE(mixer.PublishParams(voice, paused));
    Render(rig, 1024, out);
    REQUIRE(mixer.PublishParams(voice, AudioVoiceParams{}));
    Render(rig, 1024, out);
    REQUIRE(mixer.RequestStop(voice, 512));
    Render(rig, 1024, out);
    // 일시정지 fade는 64 frame이라 한 표본에 1/128씩 바뀐다.
    CHECK(LargestStep(out, 1000, out.Size()) < 1.01f * DirectGain / PauseFadeFrames);
    CHECK(StatusOf(mixer, voice).endMixFrame == 3072 + 512);

    // 자연 끝(512)과 정지 fade의 끝(256 + 256)이 같은 frame이다. 자연 끝이 이긴다.
    AudioMixerConfig config = ConfigOf();
    config.maxTailFrames = 256;
    OfflineAudioRender ends = MakeRig(config, allocator);
    const AudioVoiceHandle short1 = Play(ends, Register(ends.Mixer(), signals.ones, ShortFrames),
                                         Chain(Add(ends.Mixer(), DelayParams(), allocator), true));
    Array<float> tail(allocator);
    Render(ends, 256, tail);
    REQUIRE(ends.Mixer().RequestStop(short1, 256));
    Render(ends, 2048, tail);
    CHECK(StatusOf(ends.Mixer(), short1).endReason == AudioVoiceEndReason::NaturalEnd);
    CHECK(StatusOf(ends.Mixer(), short1).endMixFrame == ShortFrames + 256 + DefaultStopFadeFrames);
}

// 꼬리 길이의 상한에 닿으면 짧게 줄이고 끝난다.
TEST(Audio_MixerVoiceEffect_TailIsCapped) {
    SystemAllocator allocator;
    const Signals signals;
    AudioMixerConfig config = ConfigOf();
    config.maxTailFrames = 1000;
    OfflineAudioRender rig = MakeRig(config, allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioVoiceHandle voice = Play(rig, Register(mixer, signals.ones, ShortFrames),
                                        Chain(Add(mixer, DelayParams(), allocator), true));
    Array<float> out(allocator);
    Render(rig, 4096, out);
    CHECK(StatusOf(mixer, voice).state == AudioVoiceState::Finished);
    CHECK(StatusOf(mixer, voice).endMixFrame == ShortFrames + 1000 + DefaultStopFadeFrames);
}

// 일시정지하면 꼬리도 멈췄다가 이어진다. 멈춘 꼬리에 온 정지는 끝난다.
TEST(Audio_MixerVoiceEffect_PauseFreezesTail) {
    SystemAllocator allocator;
    const Signals signals;
    for (uint32 pass = 0; pass < 2; ++pass) {
        OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
        AudioMixer& mixer = rig.Mixer();
        const AudioVoiceHandle voice = Play(rig, Register(mixer, signals.ones, ShortFrames),
                                            Chain(Add(mixer, DelayParams(), allocator), true));
        // 원본은 꼬리를 남기는 정지로 끝낸다(멈춘 뒤에도 이어져야 한다).
        Array<float> out(allocator);
        Render(rig, 256, out);
        REQUIRE(mixer.RequestStop(voice, 128));
        Render(rig, 1024, out);
        AudioVoiceParams paused;
        paused.paused = true;
        REQUIRE(mixer.PublishParams(voice, paused));
        Render(rig, 20480, out);
        CHECK(StatusOf(mixer, voice).state == AudioVoiceState::Playing);
        if (pass == 1) {
            REQUIRE(mixer.RequestStop(voice, 64));
            Render(rig, 512, out);
            CHECK(StatusOf(mixer, voice).state == AudioVoiceState::Finished);
            continue;
        }

        REQUIRE(mixer.PublishParams(voice, AudioVoiceParams{}));
        Render(rig, 24576, out);
        // 멈춘 동안(20480 − 내리는 64 frame)만큼 늦게 메아리가 시작한다.
        const uint32 echo = DelayFrames + 20480 - PauseFadeFrames;
        CHECK(Near(out[echo - 1], 0.0f));
        CHECK(out[echo] > 0.4f);
        CHECK(StatusOf(mixer, voice).state == AudioVoiceState::Finished);
    }
}

// bypass는 딱 소리 없이 옮겨 가고, 다시 켜도 옛 소리가 나오지 않는다.
TEST(Audio_MixerVoiceEffect_BypassCrossfades) {
    SystemAllocator allocator;
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    AudioVoiceEffects effects = Chain(Add(mixer, DelayParams(), allocator), false);
    effects.bypassMask = 1;
    const AudioVoiceHandle voice = Play(rig, Register(mixer, signals.ones), effects, true);
    Array<float> out(allocator);
    Render(rig, 512, out);
    CHECK(out[0] == DirectGain);
    REQUIRE(mixer.PublishVoiceEffectBypass(voice, 0));
    Render(rig, 1024, out);
    // 늦춘 소리는 아직 없다(다 옮기면 조용하다).
    CHECK(Near(out[1200], 0.0f));
    CHECK(LargestStep(out, 0, out.Size()) < ClickLimit);
    REQUIRE(mixer.PublishVoiceEffectBypass(voice, 1));
    Render(rig, 12800, out);
    CHECK(out[out.Size() - 1] == DirectGain);
    // 꺼 둔 동안에도 진행해 다시 켜면 지금 소리가 난다.
    REQUIRE(mixer.PublishVoiceEffectBypass(voice, 0));
    const usize again = out.Size();
    Render(rig, 1024, out);
    CHECK(LargestStep(out, again - 1, out.Size()) < ClickLimit);
    CHECK(Near(out[out.Size() - 1], DirectGain));
    CHECK(mixer.PublishVoiceEffectBypass({voice.index, voice.generation + 1}, 0).Error() ==
          ErrorCode::StaleHandle);
}

// 게시한 값은 다음 블록부터 쓰이고, 다시 쓴 칸은 앞 효과의 값과 소리를 받지 않는다. 효과 뒤 이득은
// 꼬리에도 걸린다. 렌더는 할당하지 않는다.
TEST(Audio_MixerVoiceEffect_ParamsAndReuse) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    const Signals signals;
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioClipId clip = Register(mixer, signals.ones, ShortFrames);
    const AudioEffectHandle handle = Add(mixer, DelayParams(), system);
    const AudioVoiceHandle voice = Play(rig, clip, Chain(handle, true));
    Array<float> out(system);
    REQUIRE(out.TryReserve(65536));
    const uint64 before = allocator.Attempts();
    Render(rig, 9728, out);
    CHECK(Near(out[9700], DirectGain));
    AudioVoiceParams muted;
    muted.outputGain = 0.0f;
    muted.rampFrames = 64;
    REQUIRE(mixer.PublishParams(voice, muted));
    Render(rig, 256, out);
    CHECK(out[9900] == 0.0f);
    // 메아리가 남은 채로 끝내고 같은 효과를 다시 쓴다.
    REQUIRE(mixer.RequestStop(voice, 0, AudioStopTail::Cut));
    Render(rig, 256, out);
    CHECK(allocator.Attempts() == before);
    AudioVoiceTerminal finished[4];
    REQUIRE(mixer.CollectFinished(Span<AudioVoiceTerminal>(finished, 4)) == 1);
    REQUIRE(mixer.ReleaseVoice(voice));
    AudioVoiceParams silent;
    silent.gain = 0.0f;
    const AudioVoiceHandle next = Play(rig, clip, Chain(handle, true), false, silent);
    const usize restart = out.Size();
    Render(rig, 20480, out);
    for (usize frame = restart; frame < out.Size(); ++frame) {
        CHECK(out[frame] == 0.0f);
    }

    CHECK(StatusOf(mixer, next).state == AudioVoiceState::Finished);
    REQUIRE(mixer.CollectFinished(Span<AudioVoiceTerminal>(finished, 4)) == 1);
    REQUIRE(mixer.ReleaseVoice(next));

    // 같은 칸의 새 효과는 앞 효과에 게시한 값(0 dB)을 받지 않는다.
    REQUIRE(mixer.ReleaseEffect(handle));
    const AudioEffectHandle flat = Add(mixer, EqParams(0.0f), system);
    REQUIRE(mixer.PublishEffectParams(flat, EqParams(0.0f)));
    REQUIRE(mixer.ReleaseEffect(flat));
    const AudioEffectHandle loud = Add(mixer, EqParams(), system);
    CHECK(loud.index == flat.index);
    const AudioClipId varied = Register(mixer, signals.varied);
    (void)Play(rig, varied, Chain(loud, false));
    const usize boosted = out.Size();
    Render(rig, 1024, out);
    bool differs = false;
    for (uint32 frame = 0; frame < 1024; ++frame) {
        differs = differs || !Near(out[boosted + frame], signals.varied[frame] * DirectGain);
    }

    CHECK(differs);
    REQUIRE(mixer.PublishEffectParams(loud, EqParams(0.0f)));
    Render(rig, 4096, out);
    CHECK(Near(out[boosted + 5000], signals.varied[5000] * DirectGain));
}

// 스트림이 굶는 동안에도 메아리가 이어지고, 실패로 끝나도 꼬리를 낸다.
TEST(Audio_MixerVoiceEffect_StarvedStreamKeepsEcho) {
    SystemAllocator allocator;
    const Signals signals;
    auto ring = AudioStreamRing::TryCreate(allocator, 1, StreamRingMinFrames);
    REQUIRE(ring);
    OfflineAudioRender rig = MakeRig(ConfigOf(), allocator);
    AudioMixer& mixer = rig.Mixer();
    PlanarConstView input;
    input.channels[0] = signals.ones;
    input.channelCount = 1;
    input.frameCount = StreamStartFrames;
    REQUIRE(ring.Value()->Write(input));
    AudioStreamClipDesc desc;
    desc.ring = ring.Value().Get();
    desc.channelCount = 1;
    desc.frameCount = ClipFrames;
    desc.sampleRate = DefaultMixSampleRate;
    auto clip = mixer.RegisterStreamClip(desc);
    REQUIRE(clip);
    const AudioVoiceHandle voice =
        Play(rig, clip.Value(), Chain(Add(mixer, DelayParams(), allocator), true));
    Array<float> out(allocator);
    Render(rig, 10240, out);
    CHECK(mixer.Counters().streamStarvedFrames > 0);
    CHECK(!StatusOf(mixer, voice).sourceEnded);
    CHECK(Near(out[DelayFrames + 100], DirectGain));
    ring.Value()->MarkFailed();
    Render(rig, 24576, out);
    CHECK(Near(out[DelayFrames + 1500], DirectGain));
    CHECK(StatusOf(mixer, voice).state == AudioVoiceState::Finished);
    CHECK(StatusOf(mixer, voice).endReason == AudioVoiceEndReason::StreamFailed);
}

} // namespace audio_mixer_voice_effect_tests_file
