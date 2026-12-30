#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/EngineAudioTypes.h>
#include <EngineAudio/ReverbZoneComponent.generated.h>
#include <EngineAudio/ReverbZoneComponent.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Primitives/RenderVisualizerScene.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/Primitives/TriggerBox.h>
#include <World/World.h>
#include <World/WorldTypes.h>

// 오디오 컴포넌트가 액터의 루트가 되면 그 자리에 아이콘이 있다(Docs/Design/RocksStrata 45.3절).
// AudioComponent는 자기 아이콘이고, ReverbZoneComponent는 액터가 준 아이콘이다(모르는 시스템 상태
// 종류는 SceneComponent로 넘긴다).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
namespace audio_editor_sprite_tests_file {

namespace {

// 지금 있는 아이콘 항목의 컴포넌트만 기억하는 가짜 장면이다(아이콘은 한 번에 하나다).
class LastSpriteScene final : public RenderVisualizerScene {
public:
    Result<SlotHandle> AddVisualizer(ObjectHandle component,
                                     RenderVisualizerKind kind) noexcept override {
        ++added;
        if (kind == RenderVisualizerKind::EditorSprite) {
            sprite = component;
            spriteSlot = added;
        }

        return Result<SlotHandle>::Success(SlotHandle{added, 1});
    }

    void RemoveVisualizer(SlotHandle visualizer) noexcept override {
        if (visualizer.index == spriteSlot) {
            sprite = ObjectHandle{};
        }
    }

    void NotifyVisualizersChanged() noexcept override {
    }

    ObjectHandle sprite;
    uint32 spriteSlot = 0;
    uint32 added = 0;
};

template <class T>
void CheckRoot(World& world, LastSpriteScene& scene) noexcept {
    auto trigger = world.SpawnActor<TriggerBox>();
    REQUIRE(trigger);
    auto audio = world.AddComponent<T>(trigger.Value());
    REQUIRE(audio);
    REQUIRE(world.With<Actor>(trigger.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(audio.Value());
    }));
    CHECK(scene.sprite == audio.Value());
    REQUIRE(world.DestroyActor(trigger.Value()));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(scene.sprite.IsNull());
}

} // namespace

TEST(EditorSprite_AudioRootsShowActorPicture) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules));
    REQUIRE(RegisterEngineAudioTypes(modules));
    LastSpriteScene scene;
    WorldDesc desc;
    desc.name = "AudioEditorSprite";
    desc.context = {0x41535052ull, 1u};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.kind = WorldKind::Editor;
    auto world = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
    REQUIRE(world);
    REQUIRE(world.Value()->Initialize());
    REQUIRE(world.Value()->SetRenderVisualizerScene(&scene));
    CheckRoot<AudioComponent>(*world.Value(), scene);
    CheckRoot<ReverbZoneComponent>(*world.Value(), scene);
    REQUIRE(world.Value()->Shutdown());
    world.Value().Reset();
    CHECK(modules.Unregister().IsOk());
}

} // namespace audio_editor_sprite_tests_file

#endif
