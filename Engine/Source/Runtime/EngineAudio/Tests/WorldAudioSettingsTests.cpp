#include "CookedAudioSceneTestSupport.h"

#include <AudioAssets/MixSnapshot.generated.h>
#include <AudioAssets/MixSnapshot.h>
#include <AudioAssets/ReverbPreset.generated.h>
#include <AudioAssets/ReverbPreset.h>
#include <Base/InitializerList.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/ReverbZone.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Memory.h>
#include <World/Level.generated.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// AU11e 시험이다(Docs/Design/AudioSystem 3.63.12절): World 설정의 기본 리버브·영역 밖 설정·기본
// 믹스가 scene에 걸리는지, scene마다 따로인지, 편집·되돌리기·주 레벨 교체, 코드 값과의 순서,
// 실패한 에셋을 본다.
using namespace rocks;

namespace world_audio_settings_tests_file {

using namespace rocks::asset_test;
using namespace rocks::engine_audio_test;

namespace {

constexpr uint64 RoomAsset = 1;
constexpr uint64 HallAsset = 2;
constexpr uint64 BrokenPresetAsset = 3;
constexpr uint64 MixAsset = 4;
constexpr uint64 LastAsset = MixAsset;
constexpr uint64 MissingAsset = 99;
constexpr uint64 CodePresetKey = 0xC401;
constexpr uint64 CategoryKey = 0xC402;
constexpr double ZoneHalfExtent = 500.0;
constexpr double FarAway = 2000.0;
constexpr float WideInnerRadius = 100000.0f;
constexpr float SourceLevel = 0.2f;
// 믹스가 바뀌고 옛 믹스의 fade-out이 끝날 때까지 넉넉한 frame 수다.
constexpr uint32 MixFrames = 40;

struct SettingsScene : CookedAudioScene {
    using CookedAudioScene::CookedAudioScene;

    // 기본 리버브는 리스너가 있는 scene의 것을 쓰므로 원점에 리스너를 둔다.
    bool Prepare() noexcept {
        return PrepareTypes() && AddAsset<ReverbPreset>(RoomAsset, [](ReverbPreset&) noexcept {}) &&
               AddAsset<ReverbPreset>(
                   HallAsset, [](ReverbPreset& preset) noexcept { preset.decayTime = 4.0f; }) &&
               AddAsset<ReverbPreset>(BrokenPresetAsset,
                                      [](ReverbPreset& preset) noexcept { preset.gain = -5.0f; }) &&
               AddAsset<MixSnapshot>(MixAsset,
                                     [](MixSnapshot& mix) noexcept {
                                         mix.fadeInTime = 0.0f;
                                         mix.fadeOutTime = 0.0f;
                                     }) &&
               StartWorld("WorldAudioSettings", LastAsset) && PlaceListener();
    }

    bool PlaceListener() noexcept {
        WorldAudio().SetListener(Vec3d(), Quatd::Identity());
        return true;
    }

    // 유효 WorldSettings를 고친다.
    template <class Function>
    bool Change(Function&& function) noexcept {
        return world->WithWorldSettings<WorldSettings>(Forward<Function>(function)).IsOk();
    }

    bool SetPreset(uint64 asset) noexcept {
        return Change([asset](WorldSettings& settings) noexcept {
            settings.defaultReverb.fadeTime = 0.0f;
            (void)settings.defaultReverb.preset.TryAssign(asset != 0 ? FixedId(asset) : AssetId{},
                                                          StringView());
        });
    }

    bool SetMix(uint64 asset) noexcept {
        return Change([asset](WorldSettings& settings) noexcept {
            (void)settings.defaultBaseSoundMix.TryAssign(asset != 0 ? FixedId(asset) : AssetId{},
                                                         StringView());
        });
    }

    // 요청 → 로드 → 적용까지 돌린다.
    bool Run(uint32 frames = CookedSceneStartFrames) noexcept {
        return audio.Frames(1) && rig.Settle() && audio.Frames(frames);
    }

    AudioWorldSubsystem& WorldAudio() noexcept {
        return *world->GetSubsystem<AudioWorldSubsystem>();
    }

    AudioControlStats Stats() noexcept {
        return audio.audio->ControlStats();
    }

    static ReverbSettingsValue CodeReverb() noexcept {
        ReverbSettingsValue value;
        ReverbPresetValue preset;
        preset.presetKey = CodePresetKey;
        preset.params = DefaultReverbPresetParams();
        value.preset = preset;
        value.fadeSeconds = 0.0f;
        return value;
    }
};

bool SamePeak(float actual, float expected) noexcept {
    constexpr float Tolerance = 1.0e-3f;
    return math::Abs(actual - expected) < Tolerance;
}

// 영역의 안팎 설정을 받는, 거리에 줄지 않는 도는 소리다.
Result<SoundSourceRef> MakeAmbientSound(Allocator& allocator) noexcept {
    auto category = SharedPtr<SoundCategoryChain>::TryMake(allocator);
    if (!category) {
        return Result<SoundSourceRef>::Failure(category.Error());
    }

    category.Value()->links[0].key = CategoryKey;
    category.Value()->links[0].properties.applyAmbientVolumes = true;
    category.Value()->links[0].properties.reverb = false;
    category.Value()->depth = 1;
    SoundAttenuation attenuation;
    attenuation.shapeExtents.x = WideInnerRadius;
    SoundPlayable playable;
    playable.pcm = MakeConstantPcm(allocator, SourceLevel, TestRate);
    playable.looping = true;
    playable.attenuation = attenuation;
    playable.category = category.Value();
    return SoundSourceRef::TryCreate(allocator, playable);
}

} // namespace

// 기본 리버브: 로드하는 동안 앞 값이고, 준비되면 걸린다. 크기와 켜기는 바로 바뀐다.
TEST(EngineAudioWorldSettings_DefaultReverb) {
    AssetEnv env;
    SettingsScene scene(env);
    REQUIRE(scene.Prepare());
    CHECK(scene.Change([](WorldSettings& settings) noexcept {
        CHECK(settings.defaultReverb.apply);
        CHECK(settings.defaultReverb.preset.IsNull());
        CHECK(settings.defaultReverb.volume == 0.5f);
        CHECK(settings.defaultReverb.fadeTime == 2.0f);
        CHECK(settings.defaultAmbientZone == ZoneInteriorSettings{});
        CHECK(settings.defaultBaseSoundMix.IsNull());
    }));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    CHECK(scene.Stats().reverbPresetKey == 0);
    REQUIRE(scene.SetPreset(RoomAsset));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    CHECK(scene.Stats().reverbPresetKey == 0);
    REQUIRE(scene.Run());
    const uint64 room = scene.Stats().reverbPresetKey;
    CHECK(room != 0);
    CHECK(scene.Loader().Stats().held == 1);

    REQUIRE(scene.SetPreset(HallAsset));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    CHECK(scene.Stats().reverbPresetKey == room);
    REQUIRE(scene.Run());
    const uint64 hall = scene.Stats().reverbPresetKey;
    CHECK(hall != 0 && hall != room);

    REQUIRE(scene.Change(
        [](WorldSettings& settings) noexcept { settings.defaultReverb.volume = 0.25f; }));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    CHECK(SamePeak(scene.Stats().reverbWet, 0.25f));
    REQUIRE(scene.Change(
        [](WorldSettings& settings) noexcept { settings.defaultReverb.apply = false; }));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    CHECK(SamePeak(scene.Stats().reverbWet, 0.0f));
    REQUIRE(scene.Change(
        [](WorldSettings& settings) noexcept { settings.defaultReverb.apply = true; }));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    CHECK(SamePeak(scene.Stats().reverbWet, 0.25f));
    // 프리셋이 없으면 마지막 프리셋의 모양을 둔 채 크기만 0이 된다(3.56.6절).
    REQUIRE(scene.SetPreset(0));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    CHECK(SamePeak(scene.Stats().reverbWet, 0.0f));
    CHECK(scene.Loader().Stats().held == 0);
}

// 읽지 못한 프리셋과 다른 타입의 에셋은 리버브 없음이고, 범위 밖 값은 기본값(리버브 없음)이다.
TEST(EngineAudioWorldSettings_BrokenReverb) {
    AssetEnv env;
    SettingsScene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.SetPreset(RoomAsset) && scene.Run());
    REQUIRE(SamePeak(scene.Stats().reverbWet, 0.5f));
    for (const uint64 broken : {BrokenPresetAsset, MixAsset, MissingAsset}) {
        REQUIRE(scene.SetPreset(broken) && scene.Run());
        CHECK(SamePeak(scene.Stats().reverbWet, 0.0f));
        REQUIRE(scene.SetPreset(RoomAsset) && scene.Run());
        CHECK(SamePeak(scene.Stats().reverbWet, 0.5f));
    }

    const float notANumber = platform::BitCast<float>(uint32{0x7fc00000u});
    for (const float broken : {2.0f, notANumber}) {
        REQUIRE(scene.Change([broken](WorldSettings& settings) noexcept {
            settings.defaultReverb.volume = broken;
        }));
        REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
        CHECK(SamePeak(scene.Stats().reverbWet, 0.0f));
        REQUIRE(scene.Change(
            [](WorldSettings& settings) noexcept { settings.defaultReverb.volume = 0.5f; }));
        REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
        CHECK(SamePeak(scene.Stats().reverbWet, 0.5f));
    }
}

// 영역 밖 설정: 리스너가 밖이면 영역 안 소리에 exteriorVolume이, 범위 밖이면 기본값이 걸린다.
TEST(EngineAudioWorldSettings_AmbientZone) {
    AssetEnv env;
    SettingsScene scene(env);
    REQUIRE(scene.Prepare());
    ReverbZoneValue zone;
    zone.applyReverb = false;
    const auto shape = VolumeShape::TryBox(Vec3d(), Quatd::Identity(),
                                           Vec3d(ZoneHalfExtent, ZoneHalfExtent, ZoneHalfExtent));
    REQUIRE(shape);
    REQUIRE(scene.WorldAudio().RegisterReverbZone(shape.Value(), zone));
    scene.WorldAudio().SetListener(Vec3d(-FarAway, 0.0, 0.0), Quatd::Identity());

    auto sound = MakeAmbientSound(env.allocator);
    REQUIRE(sound);
    REQUIRE(scene.WorldAudio().PlayAt(sound.Value(), Vec3d()));
    const float plain = scene.Level(MixFrames);
    REQUIRE(plain > 0.0f);

    const auto apply = [&](float volume) noexcept {
        return scene.Change([volume](WorldSettings& settings) noexcept {
            settings.defaultAmbientZone.exteriorVolume = volume;
            settings.defaultAmbientZone.exteriorTime = 0.0f;
            settings.defaultAmbientZone.interiorTime = 0.0f;
        });
    };
    REQUIRE(apply(0.5f));
    CHECK(SamePeak(scene.Level(), plain * 0.5f));
    REQUIRE(apply(-3.0f));
    CHECK(SamePeak(scene.Level(MixFrames * 2), plain));
}

// scene마다 따로다: 한쪽이 끝나도 다른 쪽은 그대로고, 받지 않은 scene은 엔진 값을 쓴다.
TEST(EngineAudioWorldSettings_DefaultsPerScene) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    AudioEngineSubsystem& audio = *fixture.audio;
    const auto reverb = [](uint64 key) noexcept {
        ReverbSettingsValue value = SettingsScene::CodeReverb();
        value.preset.Value().presetKey = key;
        return value;
    };
    REQUIRE(audio.SetDefaultReverb(reverb(1)));
    const AudioSceneId plain = audio.RegisterScene();
    const AudioSceneId first = audio.RegisterScene();
    REQUIRE(audio.SetSceneDefaultReverb(first, reverb(2)));
    audio.SetSceneListener(first, Vec3d(), Quatd::Identity());
    REQUIRE(fixture.Frames(CookedSceneStartFrames));
    CHECK(audio.ControlStats().reverbPresetKey == 2);

    audio.UnregisterScene(first);
    CHECK(audio.SetSceneDefaultReverb(first, reverb(2)).Error() == ErrorCode::InvalidArgument);
    CHECK(audio.SetSceneDefaultInterior(first, ZoneInteriorSettings{}).Error() ==
          ErrorCode::InvalidArgument);
    audio.SetSceneListener(plain, Vec3d(), Quatd::Identity());
    REQUIRE(fixture.Frames(CookedSceneStartFrames));
    CHECK(audio.ControlStats().reverbPresetKey == 1);

    // 같은 칸을 다시 받은 scene은 옛 값을 물려받지 않는다.
    audio.UnregisterScene(plain);
    const AudioSceneId reused = audio.RegisterScene();
    audio.SetSceneListener(reused, Vec3d(), Quatd::Identity());
    REQUIRE(fixture.Frames(CookedSceneStartFrames));
    CHECK(audio.ControlStats().reverbPresetKey == 1);
}

// 영역 밖 설정도 scene마다 따로다. 영역 밖 리스너가 듣는 영역 안 소리로 본다.
TEST(EngineAudioWorldSettings_AmbientZonePerScene) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    AudioEngineSubsystem& audio = *fixture.audio;
    Array<float> chunk(fixture.allocator);
    REQUIRE(chunk.TryResize(static_cast<usize>(PumpFrames) * 2));
    const auto shape = VolumeShape::TryBox(Vec3d(), Quatd::Identity(),
                                           Vec3d(ZoneHalfExtent, ZoneHalfExtent, ZoneHalfExtent));
    auto sound = MakeAmbientSound(fixture.allocator);
    REQUIRE(shape && sound);
    ReverbZoneValue zone;
    zone.applyReverb = false;
    float levels[2] = {};
    const float volumes[2] = {0.5f, 0.25f};
    for (uint32 index = 0; index < 2; ++index) {
        const AudioSceneId scene = audio.RegisterScene();
        ZoneInteriorSettings interior;
        interior.exteriorVolume = volumes[index];
        interior.exteriorTime = 0.0f;
        interior.interiorTime = 0.0f;
        REQUIRE(audio.SetSceneDefaultInterior(scene, interior));
        REQUIRE(audio.RegisterReverbZone(scene, shape.Value(), zone));
        audio.SetSceneListener(scene, Vec3d(-FarAway, 0.0, 0.0), Quatd::Identity());
        REQUIRE(fixture.Frames(CookedSceneStartFrames));
        REQUIRE(audio.PlayAtInScene(scene, sound.Value(), Vec3d()));
        REQUIRE(fixture.Frames(CookedSceneStartFrames));
        levels[index] = CapturePeak(fixture, chunk).left;
        fixture.audio->Device()->NullOutput()->CaptureTo(Span<float>());
        audio.UnregisterScene(scene);
        REQUIRE(fixture.Frames(MixFrames));
    }

    REQUIRE(levels[0] > 0.0f);
    CHECK(SamePeak(levels[1], levels[0] * 0.5f));
}

// 기본 믹스는 게임 World에서 걸리고, 비우거나 World가 끝나면 풀린다.
TEST(EngineAudioWorldSettings_BaseMix) {
    AssetEnv env;
    SettingsScene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.SetMix(MixAsset) && scene.Run());
    CHECK(scene.Stats().activeMixes == 1);
    REQUIRE(scene.SetMix(0) && scene.Run(MixFrames));
    CHECK(scene.Stats().activeMixes == 0);
    REQUIRE(scene.SetMix(MixAsset) && scene.Run());
    CHECK(scene.Stats().activeMixes == 1);
    REQUIRE(scene.audio.engine.DestroyWorld(scene.world));
    scene.world = nullptr;
    REQUIRE(scene.audio.Frames(MixFrames));
    CHECK(scene.Stats().activeMixes == 0);
}

// 편집 World는 기본 믹스를 걸지 않고 읽지도 않는다.
TEST(EngineAudioWorldSettings_EditorWorldKeepsMix) {
    AssetEnv env;
    SettingsScene scene(env);
    scene.kind = WorldKind::Editor;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.SetMix(MixAsset) && scene.SetPreset(RoomAsset) && scene.Run());
    CHECK(scene.Stats().activeMixes == 0);
    CHECK(scene.Stats().reverbPresetKey != 0);
    CHECK(scene.Loader().Stats().requests == 1);
}

// 코드로 건 값은 설정이 다시 바뀔 때까지 남는다. 앞서 요청한 에셋이 늦게 와도 덮지 않는다.
TEST(EngineAudioWorldSettings_CodeValuesStayUntilChange) {
    AssetEnv env;
    SettingsScene scene(env);
    REQUIRE(scene.Prepare());
    // 첫 프레임 전에 건 값도 남는다.
    REQUIRE(scene.WorldAudio().SetDefaultReverb(SettingsScene::CodeReverb()));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    CHECK(scene.Stats().reverbPresetKey == CodePresetKey);

    REQUIRE(scene.SetPreset(RoomAsset));
    REQUIRE(scene.audio.Frames(1));
    REQUIRE(scene.WorldAudio().SetDefaultReverb(SettingsScene::CodeReverb()));
    REQUIRE(scene.Run());
    CHECK(scene.Stats().reverbPresetKey == CodePresetKey);
    REQUIRE(scene.SetPreset(HallAsset) && scene.Run());
    CHECK(scene.Stats().reverbPresetKey != CodePresetKey && scene.Stats().reverbPresetKey != 0);
}

// 주 레벨을 열면 그 레벨의 설정을 쓰고 옛 요청을 놓는다. 닫으면 돌아온다.
TEST(EngineAudioWorldSettings_MainLevelReplacesSettings) {
    AssetEnv env;
    SettingsScene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.SetPreset(RoomAsset) && scene.Run());
    const uint64 room = scene.Stats().reverbPresetKey;
    REQUIRE(room != 0);

    // 다른 World에서 지은 레벨을 저장해 편입 전 본문으로 읽는다.
    WorldCreateDesc desc;
    desc.name = "Author";
    auto author = scene.audio.engine.CreateWorld(desc);
    REQUIRE(author);
    auto source = author.Value()->CreateLevel("Map");
    REQUIRE(source);
    SpawnParams params;
    params.level = source.Value();
    auto settings = author.Value()->SpawnActor<WorldSettings>(params);
    REQUIRE(settings);
    REQUIRE(
        author.Value()->With<WorldSettings>(settings.Value(), [](WorldSettings& value) noexcept {
            value.defaultReverb.fadeTime = 0.0f;
            (void)value.defaultReverb.preset.TryAssign(FixedId(HallAsset), StringView());
        }));
    auto bytes = SaveObjectGraph(env.allocator, author.Value()->Objects(), author.Value()->Access(),
                                 source.Value());
    REQUIRE(bytes);
    ObjectHandle level;
    {
        World& world = *scene.world;
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        ObjectGraphLoadOptions options;
        options.worldOnlyCreationKey = permit.Value().CreationKey();
        auto body = LoadObjectGraph(env.allocator, world.Objects(), world.Objects().Types(),
                                    world.Access(), bytes.Value().View(), options);
        REQUIRE(body);
        level = body.Value().Handle();
        LevelAdoptOptions adopt;
        adopt.main = true;
        REQUIRE(world.AdoptLevel(Move(body.Value()), Move(adopt)));
    }

    REQUIRE(scene.Run());
    const uint64 hall = scene.Stats().reverbPresetKey;
    CHECK(hall != room && hall != 0);
    CHECK(scene.Loader().Stats().held == 1);
    CHECK(hall ==
          scene.HeldKey(scene.world->WorldSettingsActor(), WorldDefaultReverbAssetSlot, HallAsset));
    REQUIRE(scene.world->DestroyLevel(level));
    REQUIRE(scene.Run());
    // 앞 레벨의 RoomAsset으로 돌아온다. 다시 읽은 에셋은 새 객체라 키는 처음과 다르다.
    const uint64 restored =
        scene.HeldKey(scene.world->WorldSettingsActor(), WorldDefaultReverbAssetSlot, RoomAsset);
    CHECK(restored != 0 && scene.Stats().reverbPresetKey == restored);
    CHECK(scene.Loader().Stats().held == 1);
}

#if ROCKS_WITH_EDITOR_DATA
// 편집과 되돌리기가 바로 반영된다.
TEST(EngineAudioWorldSettings_EditAndUndo) {
    AssetEnv env;
    SettingsScene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.SetPreset(RoomAsset) && scene.Run());
    REQUIRE(SamePeak(scene.Stats().reverbWet, 0.5f));

    World& world = *scene.world;
    auto type = world.Objects().Types().Acquire(ObjectTypeIdOf<WorldSettings>());
    REQUIRE(type);
    const ObjectHandle target = world.WorldSettingsActor();
    const ObjectHandle targets[] = {target};
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(type.Value(), StringView("defaultReverb"), path));
    const Guid field = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), target, field, before));
    REQUIRE(ParsePropertyPath(type.Value(), StringView("defaultReverb.volume"), path));
    FieldValue quiet(env.allocator);
    quiet.kind = ValueKind::Float32;
    quiet.float32 = 0.125f;
    REQUIRE(EditField(world.Objects(), world.Access(), targets, path.View(), quiet,
                      EditChangeKind::Committed, EditOrigin::Tool));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    CHECK(SamePeak(scene.Stats().reverbWet, 0.125f));

    const Guid fields[] = {field};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {target, Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    CHECK(SamePeak(scene.Stats().reverbWet, 0.5f));
}
#endif

// 소리를 내지 않는 실행은 읽지 않는다.
TEST(EngineAudioWorldSettings_SilentRunDoesNotLoad) {
    AssetEnv env;
    SettingsScene scene(env, false);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.SetPreset(RoomAsset) && scene.SetMix(MixAsset));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    CHECK(scene.Loader().Stats().requests == 0);
}

} // namespace world_audio_settings_tests_file
