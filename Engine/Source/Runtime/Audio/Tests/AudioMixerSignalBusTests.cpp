#include <Audio/AudioMixer.h>
#include <Audio/OfflineAudioRender.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AU10c1 믹서 신호 버스 시험이다(Docs/Design/AudioSystem 3.54.3절): send 세 지점(PreEffect = 재생
// gain 앞, PostEffect = gain 뒤, PostAttenuation = 감쇠 뒤), 신호 버스 원본 voice가 같은 블록에
// 읽음(지연 0)과 재생 voice 사슬의 한 블록 지연, 남은 frame 자연 끝, envelope follower attack·
// release, 칸·검사 오류. Offline 렌더(블록 256, stereo, limiter 끔).
using namespace rocks;
namespace audio_mixer_signal_bus_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Block = 256;
constexpr uint32 ClipFrames = 8192;
constexpr uint32 RenderBlocks = 6;
constexpr float Tolerance = 1.0e-4f;

struct Ones {
    Ones() noexcept {
        for (float& sample : samples) {
            sample = 1.0f;
        }
    }

    float samples[ClipFrames];
};

OfflineAudioRender MakeRig(Allocator& allocator) noexcept {
    AudioMixerConfig config;
    config.blockFrames = Block;
    config.layout = ChannelLayout::Stereo;
    config.masterLimiterEnabled = false;
    config.maxVoices = 8;
    config.maxClips = 8;
    auto created = OfflineAudioRender::TryCreate(config, allocator);
    if (!created) {
        platform::Fatal("Signal bus test configuration was rejected");
    }

    return Move(created.Value());
}

AudioClipId RegisterOnes(AudioMixer& mixer, const Ones& ones) noexcept {
    AudioClipDesc desc;
    desc.channels[0] = ones.samples;
    desc.channelCount = 1;
    desc.frameCount = ClipFrames;
    desc.sampleRate = DefaultMixSampleRate;
    auto registered = mixer.RegisterClip(desc);
    if (!registered) {
        platform::Fatal("Signal bus test clip was rejected");
    }

    return registered.Value();
}

AudioSignalBusHandle Bus(AudioMixer& mixer, uint32 channels = 1) noexcept {
    auto bus = mixer.AcquireSignalBus(channels);
    if (!bus) {
        platform::Fatal("Signal bus was not acquired");
    }

    return bus.Value();
}

AudioClipId SignalClip(AudioMixer& mixer, AudioSignalBusHandle bus, uint32 frames = 0) noexcept {
    AudioSignalClipDesc desc;
    desc.bus = bus;
    desc.channelCount = 1;
    desc.frameCount = frames;
    auto registered = mixer.RegisterSignalClip(desc);
    if (!registered) {
        platform::Fatal("Signal clip was rejected");
    }

    return registered.Value();
}

// Master로 level만큼 가고 신호 send 하나를 가진 라우팅이다(send가 없으면 bus 무효).
AudioVoiceRoute RouteOf(float masterLevel, AudioSignalBusHandle bus = {},
                        AudioSignalStage stage = AudioSignalStage::PostEffect) noexcept {
    AudioVoiceRoute route = AudioMixer::MasterRoute();
    route.sends[0].level = masterLevel;
    if (bus.IsValid()) {
        route.signalSendCount = 1;
        route.signalSends[0].bus = bus;
        route.signalSends[0].stage = stage;
    }

    return route;
}

AudioVoiceHandle Play(OfflineAudioRender& rig, AudioClipId clip, bool loop,
                      const AudioVoiceRoute& route,
                      const AudioVoiceParams& params = AudioVoiceParams{}) noexcept {
    auto voice = rig.Mixer().AcquireVoice();
    if (!voice) {
        platform::Fatal("Signal bus test voice was not acquired");
    }

    auto play = rig.Mixer().PreparePlay(voice.Value(), clip, 0, loop, params, route);
    if (!play || !rig.Submit(play.Value())) {
        platform::Fatal("Signal bus test play was rejected");
    }

    return voice.Value();
}

Array<float> Render(OfflineAudioRender& rig, uint32 blocks, Allocator& allocator) noexcept {
    Array<float> output(allocator);
    if (!output.TryResize(static_cast<usize>(blocks) * Block * 2) ||
        !rig.Render(Span<float>(output.Data(), output.Size()), blocks)) {
        platform::Fatal("Signal bus test render failed");
    }

    return output;
}

float Left(const Array<float>& output, uint32 frame) noexcept {
    return output[static_cast<usize>(frame) * 2];
}

// 원본 voice(gain·감쇠)가 stage로 신호 버스에 보내고, 신호 버스 원본 voice가 Master로 낸 왼쪽
// 표본(마지막 블록 가운데)이다. 원본은 Master로 가지 않는다.
float StageLevel(AudioSignalStage stage, float gain, float attenuation) noexcept {
    SystemAllocator allocator;
    const Ones ones;
    OfflineAudioRender rig = MakeRig(allocator);
    const AudioSignalBusHandle bus = Bus(rig.Mixer());
    AudioVoiceParams params;
    params.gain = gain;
    params.attenuationGain = attenuation;
    (void)Play(rig, RegisterOnes(rig.Mixer(), ones), true, RouteOf(0.0f, bus, stage), params);
    (void)Play(rig, SignalClip(rig.Mixer(), bus), true, RouteOf(1.0f));
    const Array<float> output = Render(rig, RenderBlocks, allocator);
    return Left(output, (RenderBlocks - 1) * Block + Block / 2);
}

} // namespace

// send 세 지점: PreEffect는 재생 gain 앞(원래 크기), PostEffect는 gain 뒤(절반), PostAttenuation은
// 감쇠까지(절반 × 0.25).
TEST(Audio_SignalBusSendStages) {
    const float pre = StageLevel(AudioSignalStage::PreEffect, 0.5f, 0.25f);
    const float post = StageLevel(AudioSignalStage::PostEffect, 0.5f, 0.25f);
    const float attenuated = StageLevel(AudioSignalStage::PostAttenuation, 0.5f, 0.25f);
    CHECK(pre > 0.01f);
    CHECK(math::Abs(post / pre - 0.5f) < Tolerance);
    CHECK(math::Abs(attenuated / pre - 0.125f) < Tolerance);
}

// 지연: 보통 voice → 버스 → 재생 voice는 같은 블록(첫 블록부터 들림), 재생 voice → 버스 → 재생
// voice는 한 블록 늦다.
TEST(Audio_SignalBusLatency) {
    SystemAllocator allocator;
    const Ones ones;
    OfflineAudioRender rig = MakeRig(allocator);
    const AudioSignalBusHandle first = Bus(rig.Mixer());
    const AudioSignalBusHandle second = Bus(rig.Mixer());
    (void)Play(rig, RegisterOnes(rig.Mixer(), ones), true, RouteOf(0.0f, first));
    // X: first를 읽어 second로만 보낸다. Y: second를 읽어 Master로 낸다.
    (void)Play(rig, SignalClip(rig.Mixer(), first), true, RouteOf(0.0f, second));
    (void)Play(rig, SignalClip(rig.Mixer(), second), true, RouteOf(1.0f));
    const Array<float> output = Render(rig, 3, allocator);
    CHECK(Left(output, Block / 2) == 0.0f);
    CHECK(Left(output, Block + Block / 2) > 0.01f);

    // 같은 블록: first를 읽는 voice가 Master로 내면 첫 블록부터 들린다.
    OfflineAudioRender direct = MakeRig(allocator);
    const AudioSignalBusHandle bus = Bus(direct.Mixer());
    (void)Play(direct, RegisterOnes(direct.Mixer(), ones), true, RouteOf(0.0f, bus));
    (void)Play(direct, SignalClip(direct.Mixer(), bus), true, RouteOf(1.0f));
    const Array<float> immediate = Render(direct, 1, allocator);
    CHECK(Left(immediate, Block / 2) > 0.01f);
}

// 남은 frame 자연 끝: 1000 frame 신호 clip은 그 뒤 무음이다.
TEST(Audio_SignalBusFiniteClipEnds) {
    SystemAllocator allocator;
    const Ones ones;
    OfflineAudioRender rig = MakeRig(allocator);
    const AudioSignalBusHandle bus = Bus(rig.Mixer());
    (void)Play(rig, RegisterOnes(rig.Mixer(), ones), true, RouteOf(0.0f, bus));
    (void)Play(rig, SignalClip(rig.Mixer(), bus, 1000), false, RouteOf(1.0f));
    const Array<float> output = Render(rig, RenderBlocks, allocator);
    CHECK(Left(output, 990) > 0.01f);
    CHECK(Left(output, 1100) == 0.0f);
}

// envelope follower: 일정 신호에 attack으로 오르고(0.1 s 뒤 1 근처), 원본을 멈추면 release로
// 내린다.
TEST(Audio_SignalBusFollower) {
    SystemAllocator allocator;
    const Ones ones;
    OfflineAudioRender rig = MakeRig(allocator);
    const AudioSignalBusHandle bus = Bus(rig.Mixer());
    AudioSignalFollowerSettings settings;
    settings.bus = bus;
    auto follower = rig.Mixer().AcquireSignalFollower(settings);
    REQUIRE(follower);
    CHECK(rig.Mixer().SignalFollowerValue(follower.Value()) == 0.0f);
    const AudioVoiceHandle source =
        Play(rig, RegisterOnes(rig.Mixer(), ones), true, RouteOf(0.0f, bus));
    (void)Render(rig, 20, allocator);
    const float risen = rig.Mixer().SignalFollowerValue(follower.Value());
    CHECK(risen > 0.95f && risen <= 1.0f);
    auto stop = rig.Mixer().MakeStop(source, 0, 0);
    REQUIRE(stop);
    REQUIRE(rig.Submit(stop.Value()));
    (void)Render(rig, 20, allocator);
    const float fallen = rig.Mixer().SignalFollowerValue(follower.Value());
    CHECK(fallen < 0.5f * risen);
    REQUIRE(rig.Mixer().ReleaseSignalFollower(follower.Value()));
    CHECK(rig.Mixer().SignalFollowerValue(follower.Value()) == 0.0f);
}

// 도는 follower의 설정을 바꾸면 envelope을 이은 채 새 gain·버스로 옮겨 간다(0으로 떨어지지 않는다).
// 잘못된 설정은 거절하고 설정을 두며, 놓은 follower와 놓은 버스는 StaleHandle이다.
TEST(Audio_SignalBusFollowerUpdate) {
    SystemAllocator allocator;
    const Ones ones;
    OfflineAudioRender rig = MakeRig(allocator);
    const AudioSignalBusHandle bus = Bus(rig.Mixer());
    const AudioSignalBusHandle silent = Bus(rig.Mixer());
    AudioSignalFollowerSettings settings;
    settings.bus = bus;
    auto follower = rig.Mixer().AcquireSignalFollower(settings);
    REQUIRE(follower);
    (void)Play(rig, RegisterOnes(rig.Mixer(), ones), true, RouteOf(0.0f, bus));
    (void)Render(rig, 20, allocator);
    const float risen = rig.Mixer().SignalFollowerValue(follower.Value());
    REQUIRE(risen > 0.95f);

    // gain 0.5: release를 따라 내려가 0.5에 닿는다.
    settings.gain = 0.5f;
    REQUIRE(rig.Mixer().UpdateSignalFollower(follower.Value(), settings));
    (void)Render(rig, 1, allocator);
    const float falling = rig.Mixer().SignalFollowerValue(follower.Value());
    CHECK(falling < risen && falling > 0.5f);
    (void)Render(rig, 100, allocator);
    CHECK(math::Abs(rig.Mixer().SignalFollowerValue(follower.Value()) - 0.5f) < 0.02f);

    AudioSignalFollowerSettings invalid = settings;
    invalid.attackSeconds = 0.0f;
    invalid.gain = 1.0f;
    CHECK(rig.Mixer().UpdateSignalFollower(follower.Value(), invalid).Error() ==
          ErrorCode::InvalidArgument);
    (void)Render(rig, 1, allocator);
    CHECK(math::Abs(rig.Mixer().SignalFollowerValue(follower.Value()) - 0.5f) < 0.02f);

    // 소리 없는 버스로 옮기면 이어서 내려간다. 앞 버스는 놓을 수 있다.
    settings.bus = silent;
    REQUIRE(rig.Mixer().UpdateSignalFollower(follower.Value(), settings));
    (void)Render(rig, 1, allocator);
    const float leaving = rig.Mixer().SignalFollowerValue(follower.Value());
    CHECK(leaving > 0.0f && leaving < 0.5f);
    CHECK(rig.Mixer().ReleaseSignalBus(silent).Error() == ErrorCode::Busy);
    REQUIRE(rig.Mixer().ReleaseSignalBus(bus));
    settings.bus = bus;
    CHECK(rig.Mixer().UpdateSignalFollower(follower.Value(), settings).Error() ==
          ErrorCode::StaleHandle);
    settings.bus = silent;
    REQUIRE(rig.Mixer().ReleaseSignalFollower(follower.Value()));
    CHECK(rig.Mixer().UpdateSignalFollower(follower.Value(), settings).Error() ==
          ErrorCode::StaleHandle);
}

// 칸·검사: 채널 3 InvalidArgument, 칸 64개 뒤 CapacityExceeded, 묶인 clip이 있으면 Busy, 같은 버스·
// 지점 send 둘 InvalidArgument, 놓은 버스는 StaleHandle.
TEST(Audio_SignalBusErrors) {
    SystemAllocator allocator;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    CHECK(mixer.AcquireSignalBus(3).Error() == ErrorCode::InvalidArgument);
    const AudioSignalBusHandle bus = Bus(mixer, 2);
    const AudioClipId clip = SignalClip(mixer, bus);
    CHECK(mixer.ReleaseSignalBus(bus).Error() == ErrorCode::Busy);
    AudioVoiceRoute route = RouteOf(1.0f, bus);
    route.signalSendCount = 2;
    route.signalSends[1] = route.signalSends[0];
    auto voice = mixer.AcquireVoice();
    REQUIRE(voice);
    const Ones ones;
    const AudioClipId source = RegisterOnes(mixer, ones);
    CHECK(mixer.PreparePlay(voice.Value(), source, 0, true, AudioVoiceParams{}, route).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(mixer.PreparePlay(voice.Value(), clip, 0, false, AudioVoiceParams{}, RouteOf(1.0f))
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(mixer.UnregisterClip(clip));
    REQUIRE(mixer.ReleaseSignalBus(bus));
    CHECK(mixer.ReleaseSignalBus(bus).Error() == ErrorCode::StaleHandle);
    AudioSignalClipDesc stale;
    stale.bus = bus;
    CHECK(mixer.RegisterSignalClip(stale).Error() == ErrorCode::StaleHandle);
    uint32 acquired = 0;
    while (mixer.AcquireSignalBus(1)) {
        ++acquired;
    }

    // 막 놓은 칸 하나는 두 블록 동안 다시 쓰지 않는다.
    CHECK(acquired == MaxSignalBuses - 1);
}

} // namespace audio_mixer_signal_bus_tests_file
