#include "CookedAudioSceneTestSupport.h"

#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/AttenuationSettings.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EngineAudio/AmbientSound.generated.h>
#include <EngineAudio/AmbientSound.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioVolume.generated.h>
#include <EngineAudio/AudioVolume.h>
#include <EngineAudio/EngineAudioTypes.h>
#include <EngineAudio/ReverbZoneComponent.generated.h>
#include <TestSupport/Test.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/RenderVisualizerScene.h>
#include <World/Primitives/ShapeLineList.h>
#include <World/World.h>
#include <World/WorldTypes.h>

// 레벨에 놓는 소리 Actor와 에디터 표시 시험이다(Docs/Design/AudioSystem 3.63.14절 1·2·4·5):
// AmbientSound와 AudioVolume의 선언 컴포넌트와 기본값, 아이콘과 색, 고른 컴포넌트의 감쇠 선이
// 재생이 쓰는 감쇠와 같은지를 본다.
using namespace rocks;

namespace audio_level_actor_tests_file {

namespace {

constexpr Vec3d Place(300.0, 0.0, 50.0);

struct ActorWorld {
    explicit ActorWorld(WorldKind kind) noexcept : types(allocator), modules(types, allocator) {
        if (!RegisterWorldTypes(modules) || !RegisterEngineAudioTypes(modules)) {
            return;
        }

        WorldDesc desc;
        desc.name = "AudioLevelActors";
        desc.context = {0x414c4143ull, 1u};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize()) {
            world = Move(made.Value());
        }
    }

    ~ActorWorld() noexcept {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            world.Reset();
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    ObjectHandle Spawn() noexcept {
        Transform at;
        at.translation = Place;
        auto actor = world->SpawnActor<T>(SpawnParams::At(at));
        return actor ? actor.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
};

} // namespace

TEST(EngineAudio_AmbientSoundActor) {
    ActorWorld fixture(WorldKind::Game);
    REQUIRE(fixture.world);
    const ObjectHandle actor = fixture.Spawn<AmbientSound>();
    ObjectHandle audio;
    REQUIRE(fixture.world->With<AmbientSound>(actor, [&](AmbientSound& sound) noexcept {
        audio = sound.AudioHandle();
        CHECK(sound.RootComponent() == audio);
    }));
    REQUIRE(fixture.world->With<AudioComponent>(audio, [&](AudioComponent& component) noexcept {
        CHECK(component.autoActivate && component.allowSpatialization);
        // 컴포넌트의 기본값과 다른 하나다(동시 재생 제한에 걸리면 자리가 날 때 다시 시작한다).
        CHECK(component.remainActiveIfDropped);
        CHECK((component.WorldLocation() - Place).Length() <= 1.0e-6);
    }));
}

TEST(EngineAudio_AudioVolumeActor) {
    ActorWorld fixture(WorldKind::Game);
    REQUIRE(fixture.world);
    const ObjectHandle actor = fixture.Spawn<AudioVolume>();
    ObjectHandle box;
    ObjectHandle zone;
    REQUIRE(fixture.world->With<AudioVolume>(actor, [&](AudioVolume& volume) noexcept {
        box = volume.BoundsHandle();
        zone = volume.ZoneHandle();
        CHECK(volume.RootComponent() == box);
    }));
    REQUIRE(fixture.world->With<BoxComponent>(box, [&](BoxComponent& component) noexcept {
        const Vec3d extent = component.UnscaledBoxExtent();
        CHECK(extent.x == AudioVolume::DefaultVolumeHalfExtent && extent.y == extent.x &&
              extent.z == extent.x);
        CHECK(component.Mobility() == ComponentMobility::Static);
        CHECK(!component.CanEverAffectNavigation());
    }));
    REQUIRE(fixture.world->With<ReverbZoneComponent>(
        zone, [&](ReverbZoneComponent& component) noexcept {
            CHECK(component.Parent() == box);
            CHECK((component.WorldLocation() - Place).Length() <= 1.0e-6);
        }));
}

// 레벨에 놓은 소리는 맵을 열면 에셋을 읽은 뒤 스스로 시작한다.
TEST(EngineAudio_AmbientSoundPlaysFromLevel) {
    using namespace rocks::asset_test;
    using namespace rocks::engine_audio_test;
    constexpr uint64 WindAsset = 1;
    constexpr float WindLevel = 0.5f;
    constexpr uint32 WindFrames = TestRate * 2;
    AssetEnv env;
    CookedAudioScene scene(env);
    REQUIRE(scene.PrepareTypes());
    const Array<uint8> wind = ConstantPlatformData(env.allocator, WindLevel, WindFrames);
    REQUIRE(scene.AddClip(WindAsset, wind.View(), WindFrames) &&
            scene.StartWorld("AmbientSoundLevel", WindAsset));
    const ObjectHandle level = scene.OpenMainLevel([&](World& author, ObjectHandle map) noexcept {
        SpawnParams params;
        params.level = map;
        auto actor = author.SpawnActor<AmbientSound>(params);
        const ObjectHandle audio =
            actor ? author.FindComponent<AudioComponent>(actor.Value()) : ObjectHandle{};
        bool set = false;
        return author
                   .With<AudioComponent>(
                       audio,
                       [&](AudioComponent& component) noexcept {
                           component.allowSpatialization = false;
                           set = component.SetSoundAsset(scene.Ref<SoundSource>(WindAsset)).IsOk();
                       })
                   .IsOk() &&
               set;
    });
    REQUIRE(!level.IsNull());
    CHECK(scene.Hears(0.0f));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(WindLevel));
    const ObjectHandle audio = scene.world->FindComponent<AudioComponent>(scene.FirstActor(level));
    CHECK(scene.Ask<AudioComponent>(audio, [](AudioComponent& component) noexcept {
        return component.IsPlaying() && component.remainActiveIfDropped;
    }));
}

#if ROCKS_WITH_EDITOR_DATA

TEST(EngineAudio_AudioComponentEditorIcon) {
    ActorWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.world);
    const ObjectHandle actor = fixture.Spawn<AmbientSound>();
    ObjectHandle audio;
    REQUIRE(fixture.world->With<AmbientSound>(
        actor, [&](AmbientSound& sound) noexcept { audio = sound.AudioHandle(); }));
    REQUIRE(fixture.world->With<AudioComponent>(audio, [](AudioComponent& component) noexcept {
        CHECK(component.DisplayedEditorSprite() == editor_sprites::AudioComponent);
        CHECK(component.EditorSpriteTint() == Color::White());
        component.autoActivate = false;
        CHECK(!(component.EditorSpriteTint() == Color::White()));
    }));

    // 볼륨은 상자 선으로 보이므로 아이콘이 없다(UE와 같다).
    const ObjectHandle volume = fixture.Spawn<AudioVolume>();
    REQUIRE(fixture.world->With<AudioVolume>(volume, [&](AudioVolume& value) noexcept {
        REQUIRE(
            fixture.world->With<BoxComponent>(value.BoundsHandle(), [](BoxComponent& box) noexcept {
                CHECK(box.DisplayedEditorSprite().IsNull());
            }));
        REQUIRE(fixture.world->With<ReverbZoneComponent>(
            value.ZoneHandle(), [](ReverbZoneComponent& zone) noexcept {
                CHECK(zone.DisplayedEditorSprite().IsNull());
            }));
    }));
}

// 고른 소리의 선은 재생이 쓰는 감쇠의 것이다: 컴포넌트의 감쇠, 없으면 소리의 감쇠.
TEST(EngineAudio_AudioComponentSelectionLines) {
    ActorWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.world);
    const ObjectHandle actor = fixture.Spawn<AmbientSound>();
    ObjectHandle audio;
    REQUIRE(fixture.world->With<AmbientSound>(
        actor, [&](AmbientSound& sound) noexcept { audio = sound.AudioHandle(); }));

    constexpr usize SphereLines = 16 * 3;
    constexpr usize BoxLines = 12;
    SoundAttenuation sphere;
    sphere.shapeExtents = Vec3(40.0f, 0.0f, 0.0f);
    sphere.distance.falloffDistance = 0.0f;
    SoundAttenuation box = sphere;
    box.shape = SoundAttenuationShape::Box;
    box.shapeExtents = Vec3(10.0f, 10.0f, 10.0f);
    SoundPlayable playable;
    playable.pcm = engine_audio_test::MakeConstantPcm(fixture.allocator, 0.5f, 48000);
    playable.attenuation = sphere;
    auto sound = SoundSourceRef::TryCreate(fixture.allocator, playable);
    auto own = SharedPtr<SoundAttenuation>::TryMake(fixture.allocator, box);
    box.attenuate = false;
    auto unattenuated = SharedPtr<SoundAttenuation>::TryMake(fixture.allocator, box);
    REQUIRE(sound && own && unattenuated);

    REQUIRE(fixture.world->With<AudioComponent>(audio, [&](AudioComponent& component) noexcept {
        ShapeLineList lines(fixture.allocator);
        const auto count = [&]() noexcept {
            lines.Clear();
            component.AppendEditorSelectionLines(lines);
            return lines.Lines().Size();
        };
        CHECK(count() == 0);
        // 소리를 고르기 전이라도 컴포넌트의 감쇠는 보인다.
        REQUIRE(component.SetAttenuation(SoundAttenuationRef(own.Value())));
        CHECK(count() == BoxLines);
        REQUIRE(component.SetSound(sound.Value()));
        CHECK(count() == BoxLines);
        REQUIRE(component.SetAttenuation(SoundAttenuationRef{}));
        CHECK(count() == SphereLines);

        // 컴포넌트의 scale은 감쇠에 쓰지 않는다.
        Transform scaled = component.RelativeTransform();
        scaled.scale = Vec3d(3.0, 3.0, 3.0);
        REQUIRE(component.SetRelativeTransform(scaled));
        CHECK(count() == SphereLines);
        for (const ShapeLine& line : lines.Lines()) {
            CHECK(math::Abs((line.start - Place).Length() - 40.0) <= 1.0e-3);
        }

        // 거리 감쇠를 껐거나 2D로 내는 소리는 범위가 없다.
        REQUIRE(component.SetAttenuation(SoundAttenuationRef(unattenuated.Value())));
        CHECK(count() == 0);
        REQUIRE(component.SetAttenuation(SoundAttenuationRef{}));
        component.allowSpatialization = false;
        CHECK(count() == 0);
    }));
}

// 에디터의 편집 World에는 소리를 내는 오디오 엔진이 없다. 그래도 사운드와 감쇠 에셋을 읽어 모양을
// 그린다. 소리를 내지 않는 게임 World는 읽지 않는다.
TEST(EngineAudio_SelectionLinesWithoutAudioOutput) {
    using namespace rocks::asset_test;
    using namespace rocks::engine_audio_test;
    constexpr uint64 SphereAsset = 1;
    constexpr uint64 BoxAsset = 2;
    constexpr uint64 RangedClipAsset = 3;
    constexpr uint64 PlainClipAsset = 4;
    constexpr usize SphereLines = 16 * 3;
    constexpr usize BoxLines = 12;
    for (const WorldKind kind : {WorldKind::Editor, WorldKind::Game}) {
        AssetEnv env;
        CookedAudioScene scene(env, false);
        scene.kind = kind;
        REQUIRE(scene.PrepareTypes());
        const auto fill = [](AttenuationSettings& settings, SoundAttenuationShape shape) noexcept {
            settings.shape = shape;
            settings.shapeExtents = Vec3(10.0f, 10.0f, 10.0f);
            settings.falloffDistance = 0.0f;
        };
        REQUIRE(scene.AddAsset<AttenuationSettings>(SphereAsset, [&](auto& settings) noexcept {
            fill(settings, SoundAttenuationShape::Sphere);
        }));
        REQUIRE(scene.AddAsset<AttenuationSettings>(BoxAsset, [&](auto& settings) noexcept {
            fill(settings, SoundAttenuationShape::Box);
        }));
        ObjectRegistry& source = *env.source;
        const ObjectAccessContext access = source.OwnerAccess();
        const auto sphere = source.FindChild(access, scene.packages[0].Handle(), StringView());
        REQUIRE(sphere);
        const Array<uint8> pcm = ConstantPlatformData(env.allocator, 0.5f, TestRate);
        bool linked = false;
        REQUIRE(scene.AddClip(RangedClipAsset, pcm.View(), TestRate, [&](SoundClip& clip) noexcept {
            linked =
                source.SetReference(access, clip.Handle(), clip.attenuation, sphere.Value()).IsOk();
        }));
        REQUIRE(linked && scene.AddClip(PlainClipAsset, pcm.View(), TestRate));
        REQUIRE(scene.StartWorld("SilentSelectionLines", PlainClipAsset));

        auto actor = scene.world->SpawnActor<AmbientSound>();
        REQUIRE(actor);
        const ObjectHandle audio = scene.world->FindComponent<AudioComponent>(actor.Value());
        const auto run = [&]() noexcept {
            return scene.audio.Frames(1) && scene.rig.Settle() && scene.audio.Frames(1);
        };
        const auto count = [&]() noexcept {
            ShapeLineList lines(env.allocator);
            (void)scene.Ask<AudioComponent>(audio, [&](AudioComponent& component) noexcept {
                component.AppendEditorSelectionLines(lines);
                return true;
            });
            return lines.Lines().Size();
        };
        const auto setSound = [&](uint64 id) noexcept {
            return scene.Ask<AudioComponent>(audio, [&](AudioComponent& component) noexcept {
                return component.SetSoundAsset(scene.Ref<SoundSource>(id)).IsOk();
            });
        };
        const auto setAttenuation = [&](const SoftObjectRef<AttenuationSettings>& asset) noexcept {
            return scene.Ask<AudioComponent>(audio, [&](AudioComponent& component) noexcept {
                return component.SetAttenuationAsset(asset).IsOk();
            });
        };
        const bool shows = kind == WorldKind::Editor;
        REQUIRE(setSound(RangedClipAsset));
        CHECK(count() == 0);
        // 로드하는 동안 재생을 불러도 기다리지 않는다. 기다렸다면 로드가 끝날 때 재생을 시작하지
        // 못한 것으로 끝나 autoDestroy가 컴포넌트를 파괴한다.
        CHECK(scene.Ask<AudioComponent>(audio, [&](AudioComponent& component) noexcept {
            component.autoDestroy = true;
            return component.IsAssetLoadPending() == shows && component.Play().IsOk() &&
                   !component.IsPlaying();
        }));
        REQUIRE(run());
        CHECK(count() == (shows ? SphereLines : 0));
        CHECK(scene.Loader().Stats().requests == (shows ? 1 : 0));

        // 컴포넌트의 감쇠가 먼저다. 비우면 사운드의 감쇠로 돌아간다.
        REQUIRE(setAttenuation(scene.Ref<AttenuationSettings>(BoxAsset)) && run());
        CHECK(count() == (shows ? BoxLines : 0));
        REQUIRE(setAttenuation(SoftObjectRef<AttenuationSettings>(env.allocator)) && run());
        CHECK(count() == (shows ? SphereLines : 0));

        // 감쇠가 없는 사운드로 바꾸면 앞 사운드의 선이 바로 없어진다.
        REQUIRE(setSound(PlainClipAsset));
        CHECK(count() == 0);
        REQUIRE(run());
        CHECK(count() == 0);
    }
}

namespace {

// 다시 그리라는 알림만 세는 가짜 장면이다.
class RedrawCountScene final : public RenderVisualizerScene {
public:
    Result<SlotHandle> AddVisualizer(ObjectHandle, RenderVisualizerKind) noexcept override {
        return Result<SlotHandle>::Success(SlotHandle{++added, 1});
    }

    void RemoveVisualizer(SlotHandle) noexcept override {
    }

    void NotifyVisualizersChanged() noexcept override {
        ++notices;
    }

    uint32 added = 0;
    uint32 notices = 0;
};

} // namespace

// 선에 쓰는 에셋을 다 읽거나 다시 저장하면 선이 바뀌고, 화면을 다시 그리라고 알린다.
TEST(EngineAudio_SelectionLinesFollowSavedAttenuation) {
    using namespace rocks::asset_test;
    using namespace rocks::engine_audio_test;
    constexpr uint64 RangeAsset = 1;
    constexpr uint64 ClipAsset = 2;
    constexpr usize SphereLines = 16 * 3;
    constexpr usize BoxLines = 12;
    // 감쇠와 그것을 쓰는 클립을 쓴다.
    const auto write = [](CookedAudioAssets& scene, SoundAttenuationShape shape) noexcept {
        if (!scene.AddAsset<AttenuationSettings>(RangeAsset, [&](auto& settings) noexcept {
                settings.shape = shape;
                settings.shapeExtents = Vec3(10.0f, 10.0f, 10.0f);
                settings.falloffDistance = 0.0f;
            })) {
            return false;
        }

        ObjectRegistry& source = *scene.env.source;
        const ObjectAccessContext access = source.OwnerAccess();
        const auto range = source.FindChild(access, scene.packages[0].Handle(), StringView());
        const Array<uint8> pcm = ConstantPlatformData(scene.env.allocator, 0.5f, TestRate);
        bool linked = false;
        return range &&
               scene.AddClip(ClipAsset, pcm.View(), TestRate,
                             [&](SoundClip& clip) noexcept {
                                 linked = source
                                              .SetReference(access, clip.Handle(), clip.attenuation,
                                                            range.Value())
                                              .IsOk();
                             }) &&
               linked;
    };
    AssetEnv savedEnv;
    CookedAudioAssets saved(savedEnv);
    REQUIRE(saved.PrepareTypes() && write(saved, SoundAttenuationShape::Box) &&
            saved.Cook(ClipAsset));
    RedrawCountScene redraw;
    AssetEnv env;
    CookedAudioScene scene(env, false);
    scene.kind = WorldKind::Editor;
    scene.refreshable = true;
    REQUIRE(scene.PrepareTypes() && write(scene, SoundAttenuationShape::Sphere) &&
            scene.StartWorld("SavedSelectionLines", ClipAsset));
    REQUIRE(scene.world->SetRenderVisualizerScene(&redraw));
    const auto run = [&]() noexcept {
        return scene.audio.Frames(1) && scene.rig.Settle() && scene.audio.Frames(1);
    };
    // 하나는 소리의 감쇠를, 하나는 컴포넌트의 감쇠를 쓴다.
    ObjectHandle audio[2];
    for (ObjectHandle& handle : audio) {
        auto actor = scene.world->SpawnActor<AmbientSound>();
        REQUIRE(actor);
        handle = scene.world->FindComponent<AudioComponent>(actor.Value());
    }

    const auto count = [&](uint32 index) noexcept {
        ShapeLineList lines(env.allocator);
        (void)scene.Ask<AudioComponent>(audio[index], [&](AudioComponent& component) noexcept {
            component.AppendEditorSelectionLines(lines);
            return true;
        });
        return lines.Lines().Size();
    };
    REQUIRE(scene.Ask<AudioComponent>(audio[0], [&](AudioComponent& component) noexcept {
        return component.SetSoundAsset(scene.Ref<SoundSource>(ClipAsset)).IsOk();
    }));
    REQUIRE(scene.Ask<AudioComponent>(audio[1], [&](AudioComponent& component) noexcept {
        return component.SetAttenuationAsset(scene.Ref<AttenuationSettings>(RangeAsset)).IsOk();
    }));
    CHECK(redraw.notices == 0 && count(0) == 0 && count(1) == 0);
    REQUIRE(run());
    CHECK(redraw.notices == 2 && count(0) == SphereLines && count(1) == SphereLines);

    REQUIRE(scene.Save(saved, RangeAsset));
    // 새 판을 읽는 동안에는 옛 선을 그대로 그린다.
    CHECK(redraw.notices == 2 && count(0) == SphereLines && count(1) == SphereLines);
    REQUIRE(run());
    CHECK(redraw.notices == 4 && count(0) == BoxLines && count(1) == BoxLines);
}

#endif

} // namespace audio_level_actor_tests_file
