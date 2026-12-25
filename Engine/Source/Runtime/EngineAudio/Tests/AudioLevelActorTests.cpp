#include "CookedAudioSceneTestSupport.h"

#include <Base/Compiler.h>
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

#endif

} // namespace audio_level_actor_tests_file
