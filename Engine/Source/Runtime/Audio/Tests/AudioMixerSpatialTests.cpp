#include "TestSpatializer.h"

#include <Audio/AudioMixer.h>
#include <Audio/OfflineAudioRender.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AU10d1 믹서 공간화 plugin·앰비소닉 시험이다(Docs/Design/AudioSystem 3.55.6절): plugin hook 순서,
// plugin voice가 패닝을 건너뜀·PostAttenuation send는 plugin 출력·PreAttenuation send는 패닝한
// 원천·신호 send PostAttenuation은 plugin stereo, external send의 2D 맵, 공간 파라미터 게시,
// Soundfield voice가 회전에 따라 옮겨 감, 앰비소닉 버스 send → Master decode와 직접 decode의 일치,
// plan 형식 검사, 오프라인 재현. Offline 렌더(블록 256, stereo, limiter 끔).
using namespace rocks;
namespace audio_mixer_spatial_tests_file {

using namespace rocks::audio;
using audiotest::SpatializerEvent;
using audiotest::TestSpatializer;

namespace {

constexpr uint32 Block = 256;
constexpr uint32 ClipFrames = 8192;
constexpr uint32 RenderBlocks = 4;
constexpr float Tolerance = 1.0e-4f;
constexpr float Sqrt3 = 1.7320508075688772f;
// 가운데 표본(ramp가 끝난 뒤)이다.
constexpr uint32 ProbeFrame = (RenderBlocks - 1) * Block + Block / 2;

struct Constant {
    explicit Constant(float value) noexcept {
        for (float& sample : samples) {
            sample = value;
        }
    }

    float samples[ClipFrames];
};

// 정면 원천의 FOA 장(UE 자산 규약 — 회전 없는 decode에서 L = R)이다.
struct FrontField {
    Constant w{1.0f};
    Constant y{0.0f};
    Constant z{0.0f};
    Constant x{-Sqrt3};
};

class TestSettings final : public AudioSpatializerSettings {
public:
    uint64 TypeKey() const noexcept override {
        return 7;
    }
};

OfflineAudioRender MakeRig(Allocator& allocator, AudioSpatializer* spatializer = nullptr) noexcept {
    AudioMixerConfig config;
    config.blockFrames = Block;
    config.layout = ChannelLayout::Stereo;
    config.masterLimiterEnabled = false;
    config.maxVoices = 8;
    config.maxClips = 8;
    config.maxBuses = 8;
    config.spatializer = spatializer;
    auto created = OfflineAudioRender::TryCreate(config, allocator);
    if (!created) {
        platform::Fatal("Spatial test configuration was rejected");
    }

    return Move(created.Value());
}

AudioClipId RegisterMono(AudioMixer& mixer, const Constant& samples,
                         uint32 frames = ClipFrames) noexcept {
    AudioClipDesc desc;
    desc.channels[0] = samples.samples;
    desc.channelCount = 1;
    desc.frameCount = frames;
    desc.sampleRate = DefaultMixSampleRate;
    auto registered = mixer.RegisterClip(desc);
    if (!registered) {
        platform::Fatal("Spatial test clip was rejected");
    }

    return registered.Value();
}

AudioClipId RegisterFoa(AudioMixer& mixer, const FrontField& field) noexcept {
    AudioClipDesc desc;
    desc.channels[FoaW] = field.w.samples;
    desc.channels[FoaY] = field.y.samples;
    desc.channels[FoaZ] = field.z.samples;
    desc.channels[FoaX] = field.x.samples;
    desc.channelCount = FoaChannelCount;
    desc.frameCount = ClipFrames;
    desc.sampleRate = DefaultMixSampleRate;
    auto registered = mixer.RegisterClip(desc);
    if (!registered) {
        platform::Fatal("Spatial test FOA clip was rejected");
    }

    return registered.Value();
}

AudioBusHandle AcquireBusOrDie(AudioMixer& mixer) noexcept {
    auto bus = mixer.AcquireBus();
    if (!bus) {
        platform::Fatal("Spatial test bus was not acquired");
    }

    return bus.Value();
}

AudioBusLink BusLink(AudioBusHandle bus, AudioBusHandle parent,
                     AudioBusFormat format = AudioBusFormat::Speakers) noexcept {
    AudioBusLink link;
    link.bus = bus;
    link.parent = parent;
    link.format = format;
    return link;
}

// Master로 masterLevel, bus가 유효하면 그 버스로 level·stage send를 더한 라우팅이다.
AudioVoiceRoute RouteWith(float masterLevel, AudioBusHandle bus = {}, float level = 1.0f,
                          AudioSendStage stage = AudioSendStage::PostAttenuation) noexcept {
    AudioVoiceRoute route = AudioMixer::MasterRoute();
    route.sends[0].level = masterLevel;
    if (bus.generation != 0) {
        route.sendCount = 2;
        route.sends[1].bus = bus;
        route.sends[1].level = level;
        route.sends[1].stage = stage;
    }

    return route;
}

AudioVoiceHandle PlayVoice(OfflineAudioRender& rig, AudioClipId clip, bool loop,
                           const AudioVoiceParams& params, const AudioVoiceRoute& route,
                           const AudioVoiceSpatialization& spatialization = {}) noexcept {
    auto voice = rig.Mixer().AcquireVoice();
    if (!voice) {
        platform::Fatal("Spatial test voice was not acquired");
    }

    auto play =
        rig.Mixer().PreparePlay(voice.Value(), clip, 0, loop, params, route, spatialization);
    if (!play || !rig.Submit(play.Value())) {
        platform::Fatal("Spatial test play was rejected");
    }

    return voice.Value();
}

Array<float> RenderOut(OfflineAudioRender& rig, uint32 blocks, Allocator& allocator) noexcept {
    Array<float> output(allocator);
    if (!output.TryResize(static_cast<usize>(blocks) * Block * 2) ||
        !rig.Render(Span<float>(output.Data(), output.Size()), blocks)) {
        platform::Fatal("Spatial test render failed");
    }

    return output;
}

float LeftAt(const Array<float>& output, uint32 frame) noexcept {
    return output[static_cast<usize>(frame) * 2];
}

float RightAt(const Array<float>& output, uint32 frame) noexcept {
    return output[static_cast<usize>(frame) * 2 + 1];
}

AudioVoiceParams AzimuthParams(float azimuth) noexcept {
    AudioVoiceParams params;
    params.panMode = AudioPanMode::Azimuth;
    params.azimuthDegrees = azimuth;
    params.rightAzimuthDegrees = azimuth;
    return params;
}

AudioVoiceParams SoundfieldParams(float yawDegrees) noexcept {
    AudioVoiceParams params;
    params.panMode = AudioPanMode::Soundfield;
    auto rotation =
        Quat::TryFromAxisAngle(Vec3(0.0f, 0.0f, 1.0f), math::DegreesToRadians(yawDegrees));
    params.soundfieldRotation = rotation ? rotation.Value() : Quat::Identity();
    return params;
}

// 청자 기준 원천이 오른쪽(y > 0) 또는 왼쪽인 plugin 시작 값이다.
AudioVoiceSpatialization PluginStart(bool right,
                                     const AudioSpatializerSettings* settings = nullptr) noexcept {
    AudioVoiceSpatialization spatialization;
    spatialization.enabled = true;
    spatialization.settings = settings;
    spatialization.initial.emitterPosition = Vec3(100.0f, right ? 100.0f : -100.0f, 0.0f);
    spatialization.initial.distance = 141.0f;
    return spatialization;
}

// plugin voice(방위각 270° = 왼쪽 패닝, plugin은 오른쪽)를 route로 내고 가운데 표본을 돌려준다.
void RenderPluginVoice(const AudioVoiceRoute& route, AudioBusHandle* bus, float& left,
                       float& right) noexcept {
    SystemAllocator allocator;
    TestSpatializer plugin;
    OfflineAudioRender rig = MakeRig(allocator, &plugin);
    AudioVoiceRoute actual = route;
    if (bus != nullptr) {
        const AudioBusHandle acquired = AcquireBusOrDie(rig.Mixer());
        const AudioBusLink link = BusLink(acquired, AudioMixer::MasterBus());
        if (!rig.Mixer().PublishBusPlan(Span<const AudioBusLink>(&link, 1))) {
            platform::Fatal("Spatial test plan was rejected");
        }

        actual.sends[1].bus = acquired;
    }

    const Constant ones(1.0f);
    (void)PlayVoice(rig, RegisterMono(rig.Mixer(), ones), true, AzimuthParams(270.0f), actual,
                    PluginStart(true));
    const Array<float> output = RenderOut(rig, RenderBlocks, allocator);
    left = LeftAt(output, ProbeFrame);
    right = RightAt(output, ProbeFrame);
}

} // namespace

// plugin hook 순서: Initialize 한 번(블록·rate·voice 수·출력 채널), voice마다 Init → Process… →
// Release, 블록마다 OnAllVoicesProcessed 한 번. Init은 채널 수와 설정을 받는다.
TEST(Audio_SpatializerHookOrder) {
    SystemAllocator allocator;
    TestSpatializer plugin;
    OfflineAudioRender rig = MakeRig(allocator, &plugin);
    CHECK(plugin.InitializeCalls() == 1);
    CHECK(plugin.InitArgs().blockFrames == Block);
    CHECK(plugin.InitArgs().sampleRate == DefaultMixSampleRate);
    CHECK(plugin.InitArgs().maxVoices == 8);
    CHECK(plugin.InitArgs().outputChannels == 2);

    const Constant ones(1.0f);
    const TestSettings settings;
    (void)PlayVoice(rig, RegisterMono(rig.Mixer(), ones, 1000), false, AzimuthParams(0.0f),
                    AudioMixer::MasterRoute(), PluginStart(true, &settings));
    constexpr uint32 Blocks = 6;
    (void)RenderOut(rig, Blocks, allocator);
    CHECK(plugin.Count(SpatializerEvent::Init) == 1);
    CHECK(plugin.Count(SpatializerEvent::Release) == 1);
    CHECK(plugin.Count(SpatializerEvent::AllProcessed) == Blocks);
    CHECK(plugin.Count(SpatializerEvent::Process) >= 4);
    CHECK(plugin.LastChannels() == 1);
    CHECK(plugin.LastSettings() == &settings);

    // 순서: Init이 처음이고 Process는 Init과 Release 사이에만 있다.
    REQUIRE(plugin.EventCount() > 0);
    CHECK(plugin.Event(0) == SpatializerEvent::Init);
    bool released = false;
    for (uint32 index = 0; index < plugin.EventCount(); ++index) {
        if (plugin.Event(index) == SpatializerEvent::Release) {
            released = true;
        }

        if (plugin.Event(index) == SpatializerEvent::Process) {
            CHECK(!released);
        }
    }

    CHECK(rig.Mixer().CountersSnapshot().spatializerVoices == 0);
}

// plugin voice는 방위각 패닝을 건너뛴다: Master 출력은 plugin stereo(오른쪽)다. PostAttenuation
// send도 plugin 출력이고, PreAttenuation send는 plugin을 거치지 않은 원천을 패닝(왼쪽)한 것이다.
TEST(Audio_SpatializerReplacesPanning) {
    float left = 0.0f;
    float right = 0.0f;
    RenderPluginVoice(AudioMixer::MasterRoute(), nullptr, left, right);
    CHECK(left == 0.0f);
    CHECK(math::Abs(right - 1.0f) < Tolerance);

    AudioBusHandle bus;
    RenderPluginVoice(RouteWith(0.0f, AudioBusHandle{1, 1}, 1.0f, AudioSendStage::PostAttenuation),
                      &bus, left, right);
    CHECK(left == 0.0f);
    CHECK(math::Abs(right - 1.0f) < Tolerance);

    RenderPluginVoice(RouteWith(0.0f, AudioBusHandle{1, 1}, 1.0f, AudioSendStage::PreAttenuation),
                      &bus, left, right);
    CHECK(math::Abs(left - 1.0f) < Tolerance);
    CHECK(math::Abs(right) < Tolerance);
}

// external send plugin: plugin을 부르지만 출력은 쓰지 않고, send 원천은 2D 맵(mono → L·R 0.5)이다
// (방위각 270°를 무시).
TEST(Audio_SpatializerExternalSend) {
    SystemAllocator allocator;
    TestSpatializer plugin(true);
    OfflineAudioRender rig = MakeRig(allocator, &plugin);
    const Constant ones(1.0f);
    (void)PlayVoice(rig, RegisterMono(rig.Mixer(), ones), true, AzimuthParams(270.0f),
                    AudioMixer::MasterRoute(), PluginStart(true));
    const Array<float> output = RenderOut(rig, RenderBlocks, allocator);
    CHECK(math::Abs(LeftAt(output, ProbeFrame) - MonoUpmixLinearGain) < Tolerance);
    CHECK(math::Abs(RightAt(output, ProbeFrame) - MonoUpmixLinearGain) < Tolerance);
    CHECK(plugin.Count(SpatializerEvent::Process) >= RenderBlocks);
    CHECK(rig.Mixer().CountersSnapshot().spatializerVoices == 1);
}

// 공간 파라미터 게시: 재생 중 원천을 왼쪽으로 옮기면 다음 블록부터 L이다. 비유한 값은
// InvalidArgument, plugin 없는 믹서·plugin 상한을 넘는 채널은 PreparePlay가 거부한다.
TEST(Audio_SpatializerPublishParams) {
    SystemAllocator allocator;
    TestSpatializer plugin;
    OfflineAudioRender rig = MakeRig(allocator, &plugin);
    const Constant ones(1.0f);
    const AudioVoiceHandle voice =
        PlayVoice(rig, RegisterMono(rig.Mixer(), ones), true, AzimuthParams(0.0f),
                  AudioMixer::MasterRoute(), PluginStart(true));
    Array<float> output = RenderOut(rig, 2, allocator);
    CHECK(RightAt(output, Block + 10) > 0.5f);

    AudioSpatialParams moved;
    moved.emitterPosition = Vec3(100.0f, -50.0f, 0.0f);
    REQUIRE(rig.Mixer().PublishSpatialParams(voice, moved));
    output = RenderOut(rig, 1, allocator);
    CHECK(LeftAt(output, 10) > 0.5f);
    CHECK(RightAt(output, 10) == 0.0f);
    CHECK(math::Abs(plugin.LastParams().emitterPosition.y + 50.0f) < Tolerance);

    AudioSpatialParams invalid;
    invalid.distance = platform::PlatformMath::QuietNaN<float>();
    CHECK(rig.Mixer().PublishSpatialParams(voice, invalid).Error() == ErrorCode::InvalidArgument);

    // plugin 없는 믹서는 plugin voice를 받지 않는다.
    OfflineAudioRender plain = MakeRig(allocator);
    auto plainVoice = plain.Mixer().AcquireVoice();
    REQUIRE(plainVoice);
    CHECK(plain.Mixer()
              .PreparePlay(plainVoice.Value(), RegisterMono(plain.Mixer(), ones), 0, true,
                           AudioVoiceParams{}, AudioMixer::MasterRoute(), PluginStart(true))
              .Error() == ErrorCode::InvalidArgument);

    // mono 상한 plugin에 stereo clip은 거부한다.
    AudioClipDesc stereo;
    stereo.channels[0] = ones.samples;
    stereo.channels[1] = ones.samples;
    stereo.channelCount = 2;
    stereo.frameCount = ClipFrames;
    stereo.sampleRate = DefaultMixSampleRate;
    auto stereoClip = rig.Mixer().RegisterClip(stereo);
    REQUIRE(stereoClip);
    auto stereoVoice = rig.Mixer().AcquireVoice();
    REQUIRE(stereoVoice);
    CHECK(rig.Mixer()
              .PreparePlay(stereoVoice.Value(), stereoClip.Value(), 0, true, AudioVoiceParams{},
                           AudioMixer::MasterRoute(), PluginStart(true))
              .Error() == ErrorCode::InvalidArgument);
}

// 신호 send PostAttenuation은 plugin stereo 출력이다(오른쪽만 — 3.55.2절).
TEST(Audio_SpatializerSignalSendUsesPluginOutput) {
    SystemAllocator allocator;
    TestSpatializer plugin;
    OfflineAudioRender rig = MakeRig(allocator, &plugin);
    auto bus = rig.Mixer().AcquireSignalBus(2);
    REQUIRE(bus);
    AudioVoiceRoute route = RouteWith(0.0f);
    route.signalSendCount = 1;
    route.signalSends[0].bus = bus.Value();
    route.signalSends[0].stage = AudioSignalStage::PostAttenuation;
    const Constant ones(1.0f);
    (void)PlayVoice(rig, RegisterMono(rig.Mixer(), ones), true, AzimuthParams(270.0f), route,
                    PluginStart(true));
    AudioSignalClipDesc signal;
    signal.bus = bus.Value();
    signal.channelCount = 2;
    auto signalClip = rig.Mixer().RegisterSignalClip(signal);
    REQUIRE(signalClip);
    (void)PlayVoice(rig, signalClip.Value(), true, AudioVoiceParams{}, AudioMixer::MasterRoute());
    const Array<float> output = RenderOut(rig, RenderBlocks, allocator);
    CHECK(LeftAt(output, ProbeFrame) == 0.0f);
    CHECK(math::Abs(RightAt(output, ProbeFrame) - 1.0f) < Tolerance);
}

// Soundfield voice: 회전 없는 정면 장은 L = R, yaw ±90°는 서로 반대쪽으로 옮겨 간다. 4채널이 아닌
// clip의 Soundfield는 2D 맵으로 바꾸고 센다.
TEST(Audio_SoundfieldVoiceRotation) {
    SystemAllocator allocator;
    const FrontField field;
    float balances[3] = {};
    const float yaws[3] = {0.0f, 90.0f, -90.0f};
    for (uint32 index = 0; index < 3; ++index) {
        OfflineAudioRender rig = MakeRig(allocator);
        (void)PlayVoice(rig, RegisterFoa(rig.Mixer(), field), true, SoundfieldParams(yaws[index]),
                        AudioMixer::MasterRoute());
        const Array<float> output = RenderOut(rig, RenderBlocks, allocator);
        balances[index] = RightAt(output, ProbeFrame) - LeftAt(output, ProbeFrame);
        CHECK(LeftAt(output, ProbeFrame) + RightAt(output, ProbeFrame) > 0.1f);
        CHECK(rig.Mixer().CountersSnapshot().ambisonicVoices == 1);
    }

    CHECK(math::Abs(balances[0]) < Tolerance);
    CHECK(math::Abs(balances[1]) > 0.05f);
    CHECK(balances[1] * balances[2] < 0.0f);

    OfflineAudioRender mono = MakeRig(allocator);
    const Constant ones(1.0f);
    (void)PlayVoice(mono, RegisterMono(mono.Mixer(), ones), true, SoundfieldParams(0.0f),
                    AudioMixer::MasterRoute());
    const Array<float> output = RenderOut(mono, RenderBlocks, allocator);
    CHECK(math::Abs(LeftAt(output, ProbeFrame) - MonoUpmixLinearGain) < Tolerance);
    CHECK(mono.Mixer().CountersSnapshot().clampedParams > 0);
    CHECK(mono.Mixer().CountersSnapshot().ambisonicVoices == 0);
}

namespace {

// 앰비소닉 버스 하나(부모 Master)를 둔 rig에 voice를 bus로만 보내고 출력을 돌려준다.
Array<float> RenderThroughAmbisonicBus(const AudioVoiceParams& params, bool foaClip,
                                       AudioSendStage stage, Allocator& allocator,
                                       uint64* ambisonicBuses = nullptr) noexcept {
    OfflineAudioRender rig = MakeRig(allocator);
    const AudioBusHandle bus = AcquireBusOrDie(rig.Mixer());
    const AudioBusLink link = BusLink(bus, AudioMixer::MasterBus(), AudioBusFormat::Ambisonics);
    if (!rig.Mixer().PublishBusPlan(Span<const AudioBusLink>(&link, 1))) {
        platform::Fatal("Ambisonic bus plan was rejected");
    }

    const Constant ones(1.0f);
    const FrontField field;
    const AudioClipId clip =
        foaClip ? RegisterFoa(rig.Mixer(), field) : RegisterMono(rig.Mixer(), ones);
    (void)PlayVoice(rig, clip, true, params, RouteWith(0.0f, bus, 1.0f, stage));
    Array<float> output = RenderOut(rig, RenderBlocks, allocator);
    if (ambisonicBuses != nullptr) {
        *ambisonicBuses = rig.Mixer().CountersSnapshot().ambisonicBuses;
    }

    return output;
}

} // namespace

// 앰비소닉 버스: 왼쪽(270°) 원천은 Master decode에서 L > R, 오른쪽(90°)은 R > L이다(Post·Pre 모두).
// Soundfield voice를 버스로 보낸 결과는 Master로 바로 decode한 것과 같다(장 회전 — 3.55.3절).
TEST(Audio_AmbisonicBusDecodesToMaster) {
    SystemAllocator allocator;
    uint64 buses = 0;
    const Array<float> left = RenderThroughAmbisonicBus(
        AzimuthParams(270.0f), false, AudioSendStage::PostAttenuation, allocator, &buses);
    CHECK(buses == 1);
    CHECK(LeftAt(left, ProbeFrame) > RightAt(left, ProbeFrame) + 0.05f);
    const Array<float> right = RenderThroughAmbisonicBus(AzimuthParams(90.0f), false,
                                                         AudioSendStage::PreAttenuation, allocator);
    CHECK(RightAt(right, ProbeFrame) > LeftAt(right, ProbeFrame) + 0.05f);

    const AudioVoiceParams turned = SoundfieldParams(40.0f);
    const Array<float> viaBus =
        RenderThroughAmbisonicBus(turned, true, AudioSendStage::PostAttenuation, allocator);
    OfflineAudioRender direct = MakeRig(allocator);
    const FrontField field;
    (void)PlayVoice(direct, RegisterFoa(direct.Mixer(), field), true, turned,
                    AudioMixer::MasterRoute());
    const Array<float> straight = RenderOut(direct, RenderBlocks, allocator);
    for (uint32 frame = 0; frame < RenderBlocks * Block; frame += 37) {
        CHECK(math::Abs(LeftAt(viaBus, frame) - LeftAt(straight, frame)) < Tolerance);
        CHECK(math::Abs(RightAt(viaBus, frame) - RightAt(straight, frame)) < Tolerance);
    }
}

// plan 형식 검사: 앰비소닉 버스의 효과 체인, 스피커 버스의 앰비소닉 부모, 앰비소닉 key는
// InvalidArgument다. 앰비소닉 버스의 부모는 앰비소닉 버스여도 된다.
TEST(Audio_AmbisonicBusPlanChecks) {
    SystemAllocator allocator;
    OfflineAudioRender rig = MakeRig(allocator);
    AudioMixer& mixer = rig.Mixer();
    const AudioBusHandle field = AcquireBusOrDie(mixer);
    const AudioBusHandle child = AcquireBusOrDie(mixer);
    AudioBusLink withChain = BusLink(field, AudioMixer::MasterBus(), AudioBusFormat::Ambisonics);
    withChain.effects.chainCount = 1;
    CHECK(mixer.PublishBusPlan(Span<const AudioBusLink>(&withChain, 1)).Error() ==
          ErrorCode::InvalidArgument);

    const AudioBusLink speakerUnderField[] = {
        BusLink(field, AudioMixer::MasterBus(), AudioBusFormat::Ambisonics),
        BusLink(child, field, AudioBusFormat::Speakers)};
    CHECK(mixer.PublishBusPlan(Span<const AudioBusLink>(speakerUnderField, 2)).Error() ==
          ErrorCode::InvalidArgument);

    AudioBusLink keyed[] = {BusLink(field, AudioMixer::MasterBus(), AudioBusFormat::Ambisonics),
                            BusLink(child, AudioMixer::MasterBus(), AudioBusFormat::Speakers)};
    keyed[1].effects.chainCount = 1;
    keyed[1].effects.chains[0].effectCount = 1;
    keyed[1].effects.chains[0].keys[0] = field;
    CHECK(mixer.PublishBusPlan(Span<const AudioBusLink>(keyed, 2)).Error() ==
          ErrorCode::InvalidArgument);

    const AudioBusLink nested[] = {
        BusLink(field, AudioMixer::MasterBus(), AudioBusFormat::Ambisonics),
        BusLink(child, field, AudioBusFormat::Ambisonics)};
    CHECK(mixer.PublishBusPlan(Span<const AudioBusLink>(nested, 2)));
}

// 오프라인 재현: plugin voice·Soundfield voice·앰비소닉 버스 send가 있는 장면을 두 번 렌더하면
// bit 단위로 같다.
TEST(Audio_SpatialOfflineReproducible) {
    SystemAllocator allocator;
    auto renderScene = [&]() noexcept {
        TestSpatializer plugin;
        OfflineAudioRender rig = MakeRig(allocator, &plugin);
        const AudioBusHandle bus = AcquireBusOrDie(rig.Mixer());
        const AudioBusLink link = BusLink(bus, AudioMixer::MasterBus(), AudioBusFormat::Ambisonics);
        if (!rig.Mixer().PublishBusPlan(Span<const AudioBusLink>(&link, 1))) {
            platform::Fatal("Reproducible scene plan was rejected");
        }

        const Constant ones(0.25f);
        const FrontField field;
        (void)PlayVoice(rig, RegisterMono(rig.Mixer(), ones), true, AzimuthParams(30.0f),
                        RouteWith(0.5f, bus, 0.5f), PluginStart(false));
        (void)PlayVoice(rig, RegisterFoa(rig.Mixer(), field), true, SoundfieldParams(-25.0f),
                        RouteWith(0.3f, bus, 0.7f));
        return RenderOut(rig, RenderBlocks, allocator);
    };

    const Array<float> first = renderScene();
    const Array<float> second = renderScene();
    REQUIRE(first.Size() == second.Size());
    bool same = true;
    for (usize index = 0; index < first.Size(); ++index) {
        same = same && first[index] == second[index];
    }

    CHECK(same);
}

} // namespace audio_mixer_spatial_tests_file
