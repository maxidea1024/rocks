#include "AudioEngineTestSupport.h"

#include <Audio/Ambisonics.h>
#include <Audio/AudioSpatializer.h>
#include <AudioAssets/MixBusData.h>
#include <Config/ConfigContext.h>
#include <Core/Math/MathUtility.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <TestSupport/Test.h>

// AU10d2 엔진 공간화 plugin·앰비소닉 시험이다(Docs/Design/AudioSystem 3.55.5·3.55.6절): CVar로
// plugin 선택·없는 이름 Warning, plugin voice 출력·hook, 채널 초과·plugin 없음 fallback 계수,
// external send가 기본 버스로 가지 않음, Soundfield가 청자·emitter 회전으로 돌아감(2D는 청자만),
// 4채널이 아닌 앰비소닉 표지 무시, 앰비소닉 버스 라우팅, 장치 교체 뒤 plugin voice 유지, 에셋 검사.
using namespace rocks;
namespace audio_spatial_engine_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float SourceLevel = 0.25f;
constexpr uint32 SourceFrames = TestRate;
constexpr uint32 SettleFrames = 4;
constexpr float Sqrt3 = 1.7320508075688772f;
constexpr uint64 AmbisonicBusKey = 0x414d424942555331ull;
const char* const PluginName = "enginetest";

// 시험 plugin 상태다(factory가 함수 포인터라 파일 정적 — 시험마다 다시 채운다).
struct EngineSpatializerState {
    bool external = false;
    uint32 maxChannels = 1;
    uint32 initializes = 0;
    uint32 inits = 0;
    uint32 releases = 0;
    uint32 processes = 0;
    // 마지막 Process가 받은 거리 둘이다.
    float distance = 0.0f;
    float attenuationDistance = 0.0f;
};

EngineSpatializerState SpatializerState;

// 원천 첫 채널을 청자 기준 y 부호로 L(y ≤ 0)·R(y > 0) 한쪽에 낸다.
class EngineSpatializer final : public audio::AudioSpatializer {
public:
    Result<void> Initialize(const audio::AudioSpatializerInit& init) noexcept override {
        (void)init;
        ++SpatializerState.initializes;
        return Result<void>::Success();
    }

    uint32 MaxChannels() const noexcept override {
        return SpatializerState.maxChannels;
    }

    bool IsExternalSend() const noexcept override {
        return SpatializerState.external;
    }

    void OnInitVoice(uint32 voice, uint32 channels,
                     const audio::AudioSpatializerSettings* settings) noexcept override {
        (void)voice;
        (void)channels;
        (void)settings;
        ++SpatializerState.inits;
    }

    void OnReleaseVoice(uint32 voice) noexcept override {
        (void)voice;
        ++SpatializerState.releases;
    }

    void Process(uint32 voice, const audio::AudioSpatialParams& params,
                 const audio::PlanarConstView& input,
                 const audio::PlanarView& output) noexcept override {
        (void)voice;
        const uint32 side = params.emitterPosition.y > 0.0f ? 1u : 0u;
        for (uint32 frame = 0; frame < input.frameCount; ++frame) {
            output.channels[side][frame] = input.channels[0][frame];
        }

        SpatializerState.distance = params.distance;
        SpatializerState.attenuationDistance = params.attenuationDistance;
        ++SpatializerState.processes;
    }

    void OnAllVoicesProcessed() noexcept override {
    }
};

Result<UniquePtr<audio::AudioSpatializer>> MakeEngineSpatializer(Allocator& allocator) noexcept {
    auto made = UniquePtr<EngineSpatializer>::TryMake(allocator);
    if (!made) {
        return Result<UniquePtr<audio::AudioSpatializer>>::Failure(made.Error());
    }

    return Result<UniquePtr<audio::AudioSpatializer>>::Success(
        UniquePtr<audio::AudioSpatializer>(Move(made.Value())));
}

// 시험 동안 등록부를 프로세스 HostServices에 올린다.
class RegistryScope {
public:
    explicit RegistryScope(EngineSpatializerState state = {}) noexcept {
        SpatializerState = state;
        (void)registry_.SetFactory(PluginName, &MakeEngineSpatializer);
        registered_ = test::ProcessModules().Services().Register(registry_).IsOk();
    }

    ~RegistryScope() noexcept {
        if (registered_) {
            (void)test::ProcessModules().Services().Unregister(registry_);
        }
    }

    RegistryScope(const RegistryScope&) = delete;
    RegistryScope& operator=(const RegistryScope&) = delete;

    bool Registered() const noexcept {
        return registered_;
    }

private:
    audio::AudioSpatializerRegistry registry_;
    bool registered_ = false;
};

// audio.spatialization.plugin을 name으로 둔 설정이다(빈 이름이면 두지 않는다).
struct PluginSettings {
    explicit PluginSettings(const char* name) noexcept : fixture(test::config::DevelopmentRules()) {
        config::ConfigContext& context = fixture.Context();
        ready = RegisterEngineAudioSettings(context).IsOk();
        if (ready && name != nullptr) {
            ready = context
                        .AddAssignment(config::ConfigLayer::Session, "test",
                                       "audio.spatialization.plugin", name)
                        .IsOk();
        }

        ready = ready && context.Sync().IsOk() && context.CompleteStartup().IsOk();
    }

    test::config::ConfigFixture fixture;
    bool ready = false;
};

SoundAttenuation PluginAttenuation() noexcept {
    SoundAttenuation attenuation;
    attenuation.attenuate = false;
    attenuation.spatialization = SoundSpatializationMethod::Plugin;
    return attenuation;
}

SoundSourceRef MonoSound(AudioEngine& fixture, const Optional<SoundAttenuation>& attenuation,
                         bool ambisonic = false, uint32 channels = 1) noexcept {
    auto pcm = SoundPcm::TryAllocate(fixture.allocator, channels, SourceFrames, TestRate);
    if (!pcm) {
        return {};
    }

    for (uint32 channel = 0; channel < channels; ++channel) {
        for (float& sample : pcm.Value()->MutableChannel(channel)) {
            sample = SourceLevel;
        }
    }

    SoundPlayable playable;
    playable.pcm = SharedPtr<const SoundPcm>(Move(pcm.Value()));
    playable.looping = true;
    playable.attenuation = attenuation;
    playable.isAmbisonics = ambisonic;
    auto made = SoundSourceRef::TryCreate(fixture.allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

// 정면 원천의 FOA(W·Y·Z·X — UE 자산 규약) 4채널 앰비소닉 사운드다.
SoundSourceRef FrontFieldSound(AudioEngine& fixture,
                               const Optional<SoundAttenuation>& attenuation = {}) noexcept {
    auto pcm =
        SoundPcm::TryAllocate(fixture.allocator, audio::FoaChannelCount, SourceFrames, TestRate);
    if (!pcm) {
        return {};
    }

    const float values[audio::FoaChannelCount] = {SourceLevel, 0.0f, 0.0f, -Sqrt3 * SourceLevel};
    for (uint32 channel = 0; channel < audio::FoaChannelCount; ++channel) {
        for (float& sample : pcm.Value()->MutableChannel(channel)) {
            sample = values[channel];
        }
    }

    SoundPlayable playable;
    playable.pcm = SharedPtr<const SoundPcm>(Move(pcm.Value()));
    playable.looping = true;
    playable.attenuation = attenuation;
    playable.isAmbisonics = true;
    auto made = SoundSourceRef::TryCreate(fixture.allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

StereoPeak SteadyPeak(AudioEngine& fixture) noexcept {
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(PumpFrames) * 2) || !fixture.Frames(SettleFrames)) {
        return StereoPeak{-1.0f, -1.0f};
    }

    return CapturePeak(fixture, chunk);
}

Quatd YawQuat(double degrees) noexcept {
    auto made = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), math::DegreesToRadians(degrees));
    return made ? made.Value() : Quatd::Identity();
}

} // namespace

// CVar로 고른 plugin: 장치가 등록부 factory로 만들고 Initialize한다. Plugin 감쇠의 3D 재생은 plugin
// voice다(오른쪽 원천 → R만, hook 셋, 통계). 끝내면 Release가 온다.
TEST(EngineAudio_SpatializerSelectedByCVar) {
    RegistryScope registry;
    REQUIRE(registry.Registered());
    PluginSettings settings(PluginName);
    REQUIRE(settings.ready);
    {
        AudioEngine fixture(DeterministicOptions(true), &settings.fixture.Context());
        REQUIRE(fixture.initialized);
        CHECK(fixture.audio->SpatializerName() == StringView(PluginName));
        CHECK(SpatializerState.initializes == 1);
        const AudioSceneId scene = fixture.audio->RegisterScene();
        fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
        auto handle = fixture.audio->PlayAtInScene(scene, MonoSound(fixture, PluginAttenuation()),
                                                   Vec3d(100.0, 100.0, 0.0));
        REQUIRE(handle);
        const StereoPeak peak = SteadyPeak(fixture);
        CHECK(peak.left == 0.0f);
        CHECK(peak.right > 0.1f);
        CHECK(SpatializerState.inits == 1);
        CHECK(SpatializerState.processes > 0);
        CHECK(fixture.audio->ControlStats().spatializerVoices == 1);
        CHECK(fixture.audio->ControlStats().spatializerFallbacks == 0);
        REQUIRE(fixture.audio->Stop(handle.Value()));
        REQUIRE(fixture.RunUntilIdle());
        CHECK(SpatializerState.releases == 1);
    }
}

// 거리를 잴 자리를 따로 정하면 plugin은 두 거리를 나눠 받는다(3.64.5절).
TEST(EngineAudio_SpatializerGetsTheAttenuationDistance) {
    RegistryScope registry;
    REQUIRE(registry.Registered());
    PluginSettings settings(PluginName);
    REQUIRE(settings.ready);
    AudioEngine fixture(DeterministicOptions(true), &settings.fixture.Context());
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    fixture.audio->SetSceneListenerAttenuation(scene, Vec3d(300.0, 0.0, 0.0));
    auto handle = fixture.audio->PlayAtInScene(scene, MonoSound(fixture, PluginAttenuation()),
                                               Vec3d(300.0, 400.0, 0.0));
    REQUIRE(handle);
    CHECK(SteadyPeak(fixture).right > 0.0f);
    CHECK(SpatializerState.distance == 500.0f && SpatializerState.attenuationDistance == 400.0f);
    fixture.audio->SetSceneListenerAttenuation(scene, {});
    CHECK(SteadyPeak(fixture).right > 0.0f);
    CHECK(SpatializerState.distance == 500.0f && SpatializerState.attenuationDistance == 500.0f);
    REQUIRE(fixture.audio->Stop(handle.Value()));
    REQUIRE(fixture.RunUntilIdle());
}

// 재생 중 바꾼 감쇠의 공간화 방법은 다음 voice부터 쓴다: 그대로 두면 패닝이고, 가상이 됐다가
// 돌아오면 plugin voice다.
TEST(EngineAudio_SpatializerFollowsPlaybackAttenuationOnNextVoice) {
    RegistryScope registry;
    REQUIRE(registry.Registered());
    PluginSettings settings(PluginName);
    REQUIRE(settings.ready);
    AudioEngine fixture(DeterministicOptions(true), &settings.fixture.Context());
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    SoundAttenuation panned;
    auto handle =
        fixture.audio->PlayAtInScene(scene, MonoSound(fixture, panned), Vec3d(100.0, 100.0, 0.0));
    REQUIRE(handle);
    CHECK(SteadyPeak(fixture).right > 0.0f);
    SoundAttenuation plugin;
    plugin.spatialization = SoundSpatializationMethod::Plugin;
    auto changed = SharedPtr<SoundAttenuation>::TryMake(fixture.allocator, plugin);
    REQUIRE(changed);
    REQUIRE(fixture.audio->SetPlaybackAttenuation(handle.Value(),
                                                  SoundAttenuationRef(Move(changed.Value()))));
    CHECK(SteadyPeak(fixture).right > 0.0f);
    CHECK(fixture.audio->ControlStats().spatializerVoices == 0);

    fixture.audio->SetSceneListener(scene, Vec3d(1.0e6, 0.0, 0.0), Quatd::Identity());
    constexpr uint32 VirtualFrames = 64;
    for (uint32 frame = 0;
         frame < VirtualFrames && fixture.audio->ControlStats().virtualizations == 0; ++frame) {
        REQUIRE(fixture.Frame());
    }

    REQUIRE(fixture.audio->ControlStats().virtualizations == 1);
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    CHECK(SteadyPeak(fixture).right > 0.0f);
    CHECK(fixture.audio->ControlStats().spatializerVoices == 1);
    REQUIRE(fixture.audio->Stop(handle.Value()));
    REQUIRE(fixture.RunUntilIdle());
}

// 등록되지 않은 이름: Warning 뒤 plugin 없이 연다. Plugin 감쇠 재생은 패닝으로 내고 fallback을
// 센다.
TEST(EngineAudio_SpatializerMissingNameFallsBack) {
    PluginSettings settings("missing");
    REQUIRE(settings.ready);
    AudioEngine fixture(DeterministicOptions(true), &settings.fixture.Context());
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->SpatializerName().IsEmpty());
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    REQUIRE(fixture.audio->PlayAtInScene(scene, MonoSound(fixture, PluginAttenuation()),
                                         Vec3d(100.0, 100.0, 0.0)));
    const StereoPeak peak = SteadyPeak(fixture);
    CHECK(peak.left > 0.0f);
    CHECK(peak.right > peak.left);
    CHECK(fixture.audio->ControlStats().spatializerFallbacks == 1);
    CHECK(fixture.audio->ControlStats().spatializerVoices == 0);
}

// 채널 초과: mono 상한 plugin에 stereo 사운드는 패닝으로 내고 센다. 2D 재생(감쇠 없음)은 plugin
// 판정을 하지 않는다.
TEST(EngineAudio_SpatializerChannelFallback) {
    RegistryScope registry;
    REQUIRE(registry.Registered());
    PluginSettings settings(PluginName);
    REQUIRE(settings.ready);
    AudioEngine fixture(DeterministicOptions(true), &settings.fixture.Context());
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    REQUIRE(fixture.audio->PlayAtInScene(scene, MonoSound(fixture, PluginAttenuation(), false, 2),
                                         Vec3d(100.0, 0.0, 0.0)));
    REQUIRE(fixture.audio->Play2DInScene(scene, MonoSound(fixture, {})));
    const StereoPeak peak = SteadyPeak(fixture);
    CHECK(peak.left > 0.0f && peak.right > 0.0f);
    CHECK(fixture.audio->ControlStats().spatializerFallbacks == 1);
    CHECK(SpatializerState.inits == 0);
}

// external send plugin: plugin은 부르지만 그 재생은 기본 버스(여기서는 Master)로 가지 않는다.
TEST(EngineAudio_SpatializerExternalSkipsBaseBus) {
    EngineSpatializerState state;
    state.external = true;
    RegistryScope registry(state);
    REQUIRE(registry.Registered());
    PluginSettings settings(PluginName);
    REQUIRE(settings.ready);
    AudioEngine fixture(DeterministicOptions(true), &settings.fixture.Context());
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    REQUIRE(fixture.audio->PlayAtInScene(scene, MonoSound(fixture, PluginAttenuation()),
                                         Vec3d(100.0, 100.0, 0.0)));
    const StereoPeak peak = SteadyPeak(fixture);
    CHECK(peak.left == 0.0f && peak.right == 0.0f);
    CHECK(SpatializerState.processes > 0);
    CHECK(fixture.audio->ControlStats().spatializerVoices == 1);
}

namespace {

// 앰비소닉 사운드를 청자 회전·(3D면) 원천 회전으로 재생한 R − L이다.
float SoundfieldBalance(const Quatd& listener, bool positioned, const Quatd& source) noexcept {
    AudioEngine fixture(DeterministicOptions(true));
    if (!fixture.initialized) {
        return 0.0f;
    }

    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), listener);
    SoundAttenuation attenuation;
    attenuation.attenuate = false;
    const bool played = positioned
                            ? fixture.audio
                                  ->PlayAtInScene(scene, FrontFieldSound(fixture, attenuation),
                                                  Vec3d(100.0, 0.0, 0.0), source)
                                  .IsOk()
                            : fixture.audio->Play2DInScene(scene, FrontFieldSound(fixture)).IsOk();
    if (!played) {
        return 0.0f;
    }

    const StereoPeak peak = SteadyPeak(fixture);
    if (fixture.audio->ControlStats().ambisonicVoices != 1) {
        return 0.0f;
    }

    return peak.right - peak.left;
}

} // namespace

// Soundfield: 회전이 없으면 L = R, 청자 yaw ±90°는 서로 반대쪽, 2D 재생도 청자 회전을 걸고, 3D
// 재생은 emitter 회전도 건다.
TEST(EngineAudio_SoundfieldFollowsRotations) {
    CHECK(math::Abs(SoundfieldBalance(Quatd::Identity(), false, Quatd::Identity())) < 1.0e-4f);
    const float listenerRight = SoundfieldBalance(YawQuat(90.0), false, Quatd::Identity());
    const float listenerLeft = SoundfieldBalance(YawQuat(-90.0), false, Quatd::Identity());
    CHECK(math::Abs(listenerRight) > 0.01f);
    CHECK(listenerRight * listenerLeft < 0.0f);
    const float emitterRight = SoundfieldBalance(Quatd::Identity(), true, YawQuat(90.0));
    const float emitterLeft = SoundfieldBalance(Quatd::Identity(), true, YawQuat(-90.0));
    CHECK(math::Abs(emitterRight) > 0.01f);
    CHECK(emitterRight * emitterLeft < 0.0f);
    // 청자 × 원천: 둘이 서로 상쇄하면 회전이 없는 것과 같다.
    CHECK(math::Abs(SoundfieldBalance(YawQuat(90.0), true, YawQuat(-90.0))) < 1.0e-3f);
}

// 4채널이 아닌 앰비소닉 표지는 무시하고(계수) 보통 재생으로 낸다.
TEST(EngineAudio_AmbisonicFlagNeedsFourChannels) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->Play2D(MonoSound(fixture, {}, true)));
    const StereoPeak peak = SteadyPeak(fixture);
    CHECK(peak.left > 0.0f && peak.right > 0.0f);
    CHECK(fixture.audio->ControlStats().ambisonicsIgnored == 1);
    CHECK(fixture.audio->ControlStats().ambisonicVoices == 0);
}

// 앰비소닉 버스: 기본 버스가 앰비소닉이면 점 원천을 청자 기준 방향으로 인코드해 Master로 decode한다
// (왼쪽 원천 → L > R).
TEST(EngineAudio_AmbisonicBusRouting) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto chain = SharedPtr<MixBusChain>::TryMake(fixture.allocator);
    REQUIRE(chain);
    chain.Value()->depth = 1;
    chain.Value()->serial = NextMixBusSerial();
    chain.Value()->links[0].key = AmbisonicBusKey;
    chain.Value()->links[0].format = MixBusFormat::Ambisonics;
    REQUIRE(ValidateMixBusChain(*chain.Value()));
    SoundAttenuation attenuation;
    attenuation.attenuate = false;
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, SourceLevel, SourceFrames);
    playable.looping = true;
    playable.attenuation = attenuation;
    playable.bus = MixBusRef(chain.Value());
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(sound);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    REQUIRE(fixture.audio->PlayAtInScene(scene, sound.Value(), Vec3d(0.0, -100.0, 0.0)));
    const StereoPeak peak = SteadyPeak(fixture);
    CHECK(peak.left > peak.right + 0.01f);
    CHECK(fixture.audio->ControlStats().ambisonicBuses == 1);
}

// 버스 사슬 검사(3.55.3절): 스피커 버스는 앰비소닉 부모를 둘 수 없고, 앰비소닉 버스는 둘 다 된다.
// 감쇠 스냅숏의 방법 값 밖은 InvalidArgument다.
TEST(EngineAudio_AmbisonicBusChainValidation) {
    MixBusChain chain;
    chain.depth = 2;
    chain.links[0].key = AmbisonicBusKey;
    chain.links[1].key = AmbisonicBusKey + 1;
    chain.links[0].format = MixBusFormat::Speakers;
    chain.links[1].format = MixBusFormat::Ambisonics;
    CHECK(ValidateMixBusChain(chain).Error() == ErrorCode::InvalidArgument);
    chain.links[0].format = MixBusFormat::Ambisonics;
    CHECK(ValidateMixBusChain(chain));
    chain.links[1].format = MixBusFormat::Speakers;
    CHECK(ValidateMixBusChain(chain));

    SoundAttenuation attenuation;
    attenuation.spatialization = static_cast<SoundSpatializationMethod>(7);
    CHECK(ValidateSoundAttenuation(attenuation).Error() == ErrorCode::InvalidArgument);
}

namespace {

// 가짜 backend가 연 콜백이다(시험이 SwapFakePump로 장치 소비를 흉내 낸다).
audio::AudioOutputCallback* SwapFakeCallback = nullptr;

class SwapFake final : public audio::AudioOutputBackend {
public:
    Result<audio::AudioOutputFormat> Open(const audio::AudioOutputRequest& request,
                                          audio::AudioOutputCallback& callback) noexcept override {
        SwapFakeCallback = &callback;
        audio::AudioOutputFormat format;
        format.sampleRate = request.sampleRate != 0 ? request.sampleRate : TestRate;
        format.layout = request.layout;
        format.callbackFrames = request.callbackFrames;
        return Result<audio::AudioOutputFormat>::Success(format);
    }

    Result<void> Start() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Stop() noexcept override {
        return Result<void>::Success();
    }

    void Close() noexcept override {
        SwapFakeCallback = nullptr;
    }

    Result<uint32> EnumerateDevices(Span<audio::AudioDeviceInfo> out) noexcept override {
        (void)out;
        return Result<uint32>::Success(0);
    }

    const char* Name() const noexcept override {
        return "SpatialSwapFake";
    }

    int32 LastNativeError() const noexcept override {
        return 0;
    }

    uint32 PollDeviceEvents() noexcept override {
        return 0;
    }
};

Result<UniquePtr<audio::AudioOutputBackend>> MakeSwapFake(Allocator& allocator) noexcept {
    auto made = UniquePtr<SwapFake>::TryMake(allocator);
    if (!made) {
        return Result<UniquePtr<audio::AudioOutputBackend>>::Failure(made.Error());
    }

    return Result<UniquePtr<audio::AudioOutputBackend>>::Success(
        UniquePtr<audio::AudioOutputBackend>(Move(made.Value())));
}

// 엔진 프레임 하나 뒤 가짜 장치 콜백으로 PumpFrames를 소비하며 렌더한다(stereo).
bool SwapFakeFrame(AudioEngine& fixture) noexcept {
    if (!fixture.engine.RunFrame()) {
        return false;
    }

    constexpr uint32 Chunk = 256;
    float buffer[Chunk * 2] = {};
    fixture.audio->Device()->RenderAvailable();
    for (uint32 done = 0; done < PumpFrames && SwapFakeCallback != nullptr; done += Chunk) {
        audio::AudioOutputView view;
        view.data = buffer;
        view.frames = Chunk;
        view.channels = 2;
        SwapFakeCallback->Fill(view);
        fixture.audio->Device()->RenderAvailable();
    }

    return true;
}

bool SwapFakeFrames(AudioEngine& fixture, uint32 count) noexcept {
    for (uint32 frame = 0; frame < count; ++frame) {
        if (!SwapFakeFrame(fixture)) {
            return false;
        }
    }

    return true;
}

} // namespace

// 장치 교체는 믹서·AudioRT를 그대로 두고 backend만 바꾼다(3.50.8절): plugin voice는 이어지고 hook을
// 다시 부르지 않는다.
TEST(EngineAudio_SpatializerSurvivesDeviceSwap) {
    RegistryScope registry;
    REQUIRE(registry.Registered());
    PluginSettings settings(PluginName);
    REQUIRE(settings.ready);
    AudioEngineHostOptions options = DeterministicOptions(true);
    options.useBackend = true;
    options.backendFactory = &MakeSwapFake;
    AudioEngine fixture(options, &settings.fixture.Context());
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    REQUIRE(fixture.audio->PlayAtInScene(scene, MonoSound(fixture, PluginAttenuation()),
                                         Vec3d(100.0, 100.0, 0.0)));
    REQUIRE(SwapFakeFrames(fixture, SettleFrames));
    REQUIRE(SpatializerState.inits == 1);
    const uint32 swaps = fixture.audio->OutputDeviceInfo()->swaps;
    REQUIRE(fixture.audio->SwapDevice(audio::AudioDeviceId{}));
    REQUIRE(SwapFakeFrames(fixture, SettleFrames));
    CHECK(fixture.audio->OutputDeviceInfo()->swaps == swaps + 1);
    CHECK(SpatializerState.inits == 1);
    CHECK(SpatializerState.releases == 0);
    CHECK(SpatializerState.initializes == 1);
    CHECK(fixture.audio->ControlStats().spatializerVoices == 1);
}

} // namespace audio_spatial_engine_tests_file
