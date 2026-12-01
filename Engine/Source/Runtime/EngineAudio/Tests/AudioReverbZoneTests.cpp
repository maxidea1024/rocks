#include "AudioEngineTestSupport.h"

#include <Audio/AudioEffect.h>
#include <Audio/Decibels.h>
#include <Core/Math/MathUtility.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/ReverbZoneComponent.h>
#include <EngineAudio/ReverbZoneComponent.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Primitives/BoxComponent.generated.h>

// AU7h2a 리버브 존 시험이다(Docs/Design/AudioSystem 3.48.5절).
// - 영역 판정: priority·동률(id)·hysteresis·빼면 즉시 나옴.
// - 장치 리버브 선택: 영역 > 기본, 켠 리버브 priority, applyReverb 거짓 → 기본.
// - 영역 효과 교체: 들어가면 버스 체인이 바뀌고 나오면 돌아온다.
// - 등록 검사·용량, ReverbZoneComponent(부착 부모 Box 형상).
// 리스너만 움직이므로 출력 대신 계수(reverbZoneId·reverbPresetKey·reverbWet)로 단언한다.
using namespace rocks;
namespace audio_reverb_zone_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float LevelTolerance = 1.0e-4f;
constexpr uint32 SettleFrames = 2;
constexpr uint32 StartFrames = 6;
constexpr double ZoneHalfExtent = 500.0;
constexpr double InsideHysteresis = 505.0;
constexpr double BeyondHysteresis = 520.0;
constexpr uint64 RoomPresetKey = 0xA201;
constexpr uint64 HallPresetKey = 0xA202;
constexpr uint64 LoudPresetKey = 0xA203;
constexpr uint64 ZoneBusKey = 0xE301;
constexpr uint64 LimiterPresetKey = 0xA301;
constexpr float LimiterThresholdDb = -30.0f;
constexpr float SourceValue = 0.2f;
constexpr float DirectLevel = 0.1f;
constexpr uint64 ActivatedTag = 7;

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= LevelTolerance;
}

ReverbPresetValue Preset(uint64 key) noexcept {
    ReverbPresetValue value;
    value.presetKey = key;
    value.params = DefaultReverbPresetParams();
    return value;
}

VolumeShape Box(double halfExtent) noexcept {
    auto made =
        VolumeShape::TryBox(Vec3d(), Quatd::Identity(), Vec3d(halfExtent, halfExtent, halfExtent));
    return made ? made.Value() : VolumeShape{};
}

ReverbZoneValue Zone(float priority, uint64 presetKey, float volume = 0.5f) noexcept {
    ReverbZoneValue value;
    value.priority = priority;
    value.preset = Preset(presetKey);
    value.reverbVolume = volume;
    value.reverbFadeSeconds = 0.0f;
    return value;
}

// 리버브 없음 기본(fade 0 — 전환을 기다리지 않게)이다.
ReverbSettingsValue NoDefault() noexcept {
    ReverbSettingsValue value;
    value.fadeSeconds = 0.0f;
    return value;
}

AudioControlStats Stats(AudioEngine& fixture) noexcept {
    return fixture.audio->ControlStats();
}

} // namespace

// 영역 판정: 안이면 그 영역, 겹치면 priority 높은 것, 동률은 먼저 등록한 것. 지금 영역은 10 cm
// 안이면 남고 더 멀면 나온다. 빼면 즉시 나온다.
TEST(EngineAudio_ReverbZoneSelection) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->SetDefaultReverb(NoDefault()));
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    auto room =
        fixture.audio->RegisterReverbZone(scene, Box(ZoneHalfExtent), Zone(1.0f, RoomPresetKey));
    REQUIRE(room);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == room.Value());
    CHECK(Stats(fixture).reverbPresetKey == RoomPresetKey);
    CHECK(Near(Stats(fixture).reverbWet, 0.5f));

    auto hall =
        fixture.audio->RegisterReverbZone(scene, Box(ZoneHalfExtent), Zone(2.0f, HallPresetKey));
    auto tie =
        fixture.audio->RegisterReverbZone(scene, Box(ZoneHalfExtent), Zone(1.0f, LoudPresetKey));
    REQUIRE(hall && tie);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == hall.Value());
    fixture.audio->UnregisterReverbZone(hall.Value());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == room.Value());

    // hysteresis: 경계 밖 5 cm는 남고 20 cm는 나온다(동률 tie도 같은 경계라 함께 나온다).
    fixture.audio->SetSceneListener(scene, Vec3d(InsideHysteresis, 0.0, 0.0), Quatd::Identity());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == room.Value());
    fixture.audio->SetSceneListener(scene, Vec3d(BeyondHysteresis, 0.0, 0.0), Quatd::Identity());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == 0);
    CHECK(Stats(fixture).reverbWet == 0.0f);

    // 지금 영역을 빼면 경계 안이어도 바로 나온다.
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == room.Value());
    fixture.audio->UnregisterReverbZone(room.Value());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == tie.Value());
}

// 장치 리버브 선택: 켠 리버브는 영역 priority보다 높을 때만 이기고, 영역 applyReverb가 거짓이면
// (기본 리버브 중이라) priority와 상관없이 이긴다.
TEST(EngineAudio_ReverbZoneActivatedPriority) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->SetDefaultReverb(NoDefault()));
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    auto room =
        fixture.audio->RegisterReverbZone(scene, Box(ZoneHalfExtent), Zone(1.0f, RoomPresetKey));
    REQUIRE(room);
    REQUIRE(fixture.audio->ActivateReverb(ActivatedTag, Preset(HallPresetKey), 0.5f, 1.0f, 0.0f));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbPresetKey == RoomPresetKey);
    REQUIRE(fixture.audio->ActivateReverb(ActivatedTag, Preset(HallPresetKey), 2.0f, 1.0f, 0.0f));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbPresetKey == HallPresetKey);
    CHECK(Near(Stats(fixture).reverbWet, 1.0f));

    ReverbZoneValue dry = Zone(5.0f, RoomPresetKey);
    dry.applyReverb = false;
    REQUIRE(fixture.audio->UpdateReverbZone(room.Value(), dry));
    REQUIRE(fixture.audio->ActivateReverb(ActivatedTag, Preset(HallPresetKey), 0.5f, 1.0f, 0.0f));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbPresetKey == HallPresetKey);
    REQUIRE(fixture.audio->DeactivateReverb(ActivatedTag));
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbWet == 0.0f);
}

// 영역 효과 교체: 리스너가 들어가면 영역의 버스 체인(limiter)이 걸리고 나오면 풀린다.
TEST(EngineAudio_ReverbZoneBusOverride) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->SetDefaultReverb(NoDefault()));
    const AudioSceneId scene = fixture.audio->RegisterScene();
    fixture.audio->SetSceneListener(scene, Vec3d(BeyondHysteresis * 4.0, 0.0, 0.0),
                                    Quatd::Identity());
    auto busChain = SharedPtr<MixBusChain>::TryMake(fixture.allocator);
    auto effects = SharedPtr<BusEffectChainValue>::TryMake(fixture.allocator);
    REQUIRE(busChain && effects);
    busChain.Value()->links[0].key = ZoneBusKey;
    busChain.Value()->depth = 1;
    busChain.Value()->serial = NextMixBusSerial();
    BusEffectValue limiter;
    limiter.presetKey = LimiterPresetKey;
    limiter.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Dynamics);
    audio::DynamicsSettings& settings = limiter.params.dynamics.settings;
    settings.mode = audio::DynamicsMode::Limiter;
    settings.peakMode = audio::EnvelopePeakMode::Peak;
    settings.linkMode = audio::DynamicsLinkMode::Disabled;
    settings.thresholdDb = LimiterThresholdDb;
    settings.kneeBandwidthDb = 0.0f;
    settings.lookaheadMs = 0.0f;
    settings.attackMs = audio::MinDynamicsAttackMs;
    settings.releaseMs = audio::MinDynamicsReleaseMs;
    settings.analogMode = false;
    effects.Value()->count = 1;
    effects.Value()->entries[0] = limiter;
    effects.Value()->serial = NextMixBusSerial();
    ReverbZoneValue zone = Zone(1.0f, RoomPresetKey);
    zone.overrideCount = 1;
    zone.overrides[0].bus = MixBusRef(busChain.Value());
    zone.overrides[0].chain = BusEffectChainRef(effects.Value());
    REQUIRE(fixture.audio->RegisterReverbZone(scene, Box(ZoneHalfExtent), zone));

    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(fixture.allocator, SourceValue, TestRate);
    playable.looping = true;
    playable.bus = MixBusRef(busChain.Value());
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    REQUIRE(sound);
    REQUIRE(fixture.audio->Play2D(sound.Value()).IsOk());
    Array<float> chunk(fixture.allocator);
    REQUIRE(chunk.TryResize(static_cast<usize>(PumpFrames) * 2));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(CapturePeak(fixture, chunk).left, DirectLevel));
    fixture.audio->SetSceneListener(scene, Vec3d(), Quatd::Identity());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(CapturePeak(fixture, chunk).left, audio::DecibelsToLinear(LimiterThresholdDb)));
    fixture.audio->SetSceneListener(scene, Vec3d(BeyondHysteresis * 4.0, 0.0, 0.0),
                                    Quatd::Identity());
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(Near(CapturePeak(fixture, chunk).left, DirectLevel));
}

// 리스너를 받지 않은 scene은 질의하지 않는다(원점 영역 무시), applyReverb 거짓 영역은 기본 리버브를
// 쓰고 장치 영역은 그 영역이다, scene을 내리면 그 영역이 풀린다.
TEST(EngineAudio_ReverbZoneScenes) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    ReverbSettingsValue hall;
    hall.preset = Preset(HallPresetKey);
    hall.volume = 0.3f;
    hall.fadeSeconds = 0.0f;
    REQUIRE(fixture.audio->SetDefaultReverb(hall));
    const AudioSceneId silent = fixture.audio->RegisterScene();
    const AudioSceneId heard = fixture.audio->RegisterScene();
    REQUIRE(
        fixture.audio->RegisterReverbZone(silent, Box(ZoneHalfExtent), Zone(9.0f, LoudPresetKey)));
    fixture.audio->SetSceneListener(heard, Vec3d(), Quatd::Identity());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == 0);
    CHECK(Stats(fixture).reverbPresetKey == HallPresetKey);
    CHECK(Near(Stats(fixture).reverbWet, 0.3f));

    ReverbZoneValue dry = Zone(1.0f, RoomPresetKey);
    dry.applyReverb = false;
    auto zone = fixture.audio->RegisterReverbZone(heard, Box(ZoneHalfExtent), dry);
    REQUIRE(zone);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == zone.Value());
    CHECK(Stats(fixture).reverbPresetKey == HallPresetKey);

    fixture.audio->UnregisterScene(heard);
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == 0);
}

// 등록 검사·용량: 죽은 scene·잘못된 값은 InvalidArgument, MaxReverbZones를 넘으면 CapacityExceeded.
TEST(EngineAudio_ReverbZoneRegistration) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    const AudioSceneId scene = fixture.audio->RegisterScene();
    CHECK(fixture.audio
              ->RegisterReverbZone(AudioSceneId{}, Box(ZoneHalfExtent), Zone(0.0f, RoomPresetKey))
              .Error() == ErrorCode::InvalidArgument);
    ReverbZoneValue bad = Zone(0.0f, RoomPresetKey);
    bad.interior.interiorVolume = 2.0f;
    CHECK(fixture.audio->RegisterReverbZone(scene, Box(ZoneHalfExtent), bad).Error() ==
          ErrorCode::InvalidArgument);
    for (uint32 index = 0; index < MaxReverbZones; ++index) {
        REQUIRE(fixture.audio->RegisterReverbZone(scene, Box(ZoneHalfExtent),
                                                  Zone(0.0f, RoomPresetKey)));
    }

    CHECK(fixture.audio->RegisterReverbZone(scene, Box(ZoneHalfExtent), Zone(0.0f, RoomPresetKey))
              .Error() == ErrorCode::CapacityExceeded);
}

// ReverbZoneComponent: 부착 부모 Box의 형상으로 등록되고, World 리스너가 안이면 그 영역이다.
TEST(EngineAudio_ReverbZoneComponent) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->SetDefaultReverb(NoDefault()));
    WorldSubsystemType subsystems[1] = {AudioWorldSubsystem::Type()};
    WorldCreateDesc desc;
    desc.name = "ReverbZoneTest";
    desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
    auto created = fixture.engine.CreateWorld(desc);
    REQUIRE(created);
    World& world = *created.Value();
    AudioWorldSubsystem* audio = world.GetSubsystem<AudioWorldSubsystem>();
    REQUIRE(audio != nullptr);
    auto actor = world.SpawnActorDeferred<Actor>();
    REQUIRE(actor);
    auto box = world.AddComponent<BoxComponent>(actor.Value());
    auto zone = world.AddComponent<ReverbZoneComponent>(actor.Value());
    REQUIRE(box && zone);
    REQUIRE(world.With<Actor>(
        actor.Value(), [&](Actor& owner) noexcept { return owner.SetRootComponent(box.Value()); }));
    REQUIRE(world.With<BoxComponent>(box.Value(), [&](BoxComponent& shape) noexcept {
        return shape.SetBoxExtent(Vec3d(ZoneHalfExtent, ZoneHalfExtent, ZoneHalfExtent));
    }));
    REQUIRE(
        world.With<ReverbZoneComponent>(zone.Value(), [&](ReverbZoneComponent& reverb) noexcept {
            reverb.priority = 1.0f;
            reverb.reverbFadeTime = 0.0f;
            reverb.SetReverbPreset(Preset(RoomPresetKey));
            return reverb.AttachTo(box.Value());
        }));
    REQUIRE(world.FinishSpawning(actor.Value()));
    uint64 id = 0;
    REQUIRE(
        world.With<ReverbZoneComponent>(zone.Value(), [&](ReverbZoneComponent& reverb) noexcept {
            id = reverb.ZoneId();
            return Result<void>::Success();
        }));
    CHECK(id != 0);
    audio->SetListener(Vec3d(), Quatd::Identity());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == id);
    CHECK(Stats(fixture).reverbPresetKey == RoomPresetKey);
    audio->SetListener(Vec3d(BeyondHysteresis * 4.0, 0.0, 0.0), Quatd::Identity());
    REQUIRE(fixture.Frames(SettleFrames));
    CHECK(Stats(fixture).reverbZoneId == 0);
    REQUIRE(fixture.engine.DestroyWorld(&world));
}

} // namespace audio_reverb_zone_tests_file
