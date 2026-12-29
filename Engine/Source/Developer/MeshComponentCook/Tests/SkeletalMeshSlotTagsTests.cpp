// 슬롯 레이어의 레벨 태그 시험이다(Docs/Design/AnimationComposition 13.17.5절): 컴포넌트들의 슬롯을
// 하나씩 내고, 레이어가 없는 컴포넌트도 태그 하나를 낸다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"

#include <AnimationTools/AnimationSlotTag.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <MeshComponentCook/SkeletalMeshSlotTags.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/AnimationSlotLayer.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

namespace rocks::test::skeletal_mesh_slot_tags_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr uint64 SlotTagsContextHigh = 0x534c4f5454414753ull;

struct SlotTagsScene {
    SlotTagsScene() noexcept
        : hooks(env.allocator, env.types), tokens(env.allocator), nodes(env.allocator) {
        if (!env.Ready() || !RegisterWorldIntegrationTypes(env.modules) ||
            !RegisterSkeletalMeshSlotTags(hooks, tokens)) {
            return;
        }

        WorldDesc desc;
        desc.name = "SkeletalMeshSlotTags";
        desc.kind = WorldKind::Editor;
        desc.context = {SlotTagsContextHigh, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.objects.names = &env.names;
        auto opened = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (opened && opened.Value()->Initialize()) {
            world = Move(opened.Value());
            ready = true;
        }
    }

    ~SlotTagsScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }
    }

    // slots마다 온몸을 덮는 레이어를 가진 컴포넌트를 놓는다.
    bool Add(Span<const StringView> slots) noexcept {
        auto actor = world->SpawnActor<StaticMeshActor>();
        if (!actor) {
            return false;
        }

        auto component = world->AddComponent<SkeletalMeshComponent>(actor.Value());
        Array<AnimationSlotLayer> layers(env.allocator);
        for (const StringView slot : slots) {
            AnimationSlotLayer layer(env.allocator);
            const auto name = env.names.TryIntern(slot);
            if (!name) {
                return false;
            }

            layer.slot = name.Value();
            if (!layers.TryPushBack(Move(layer))) {
                return false;
            }
        }

        return component &&
               world
                   ->With<SkeletalMeshComponent>(component.Value(),
                                                 [&](SkeletalMeshComponent& value) noexcept {
                                                     return value.SetSlotLayers(layers.View());
                                                 })
                   .IsOk() &&
               nodes.TryPushBack(component.Value()).IsOk();
    }

    bool Collect(LevelNodeTagSink& sink) noexcept {
        return CollectLevelNodeTags(env.allocator, hooks, world->Objects(), world->Access(),
                                    nodes.View(), sink)
            .IsOk();
    }

    AssetEnv env;
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> tokens;
    Array<ObjectHandle> nodes;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

TEST(SkeletalMeshSlotTags_NameTheSlots) {
    SlotTagsScene scene;
    REQUIRE(scene.ready);
    {
        LevelNodeTagSink none(scene.env.allocator);
        REQUIRE((scene.Collect(none) && none.Tags().IsEmpty()));
    }

    // 레이어가 없는 컴포넌트다.
    REQUIRE(scene.Add({}));
    LevelNodeTagSink empty(scene.env.allocator);
    REQUIRE((scene.Collect(empty) && empty.Tags().Size() == 1));
    CHECK(empty.Tags()[0].key.View() == AnimationSlotLayerTagKey &&
          empty.Tags()[0].value.View() == NoAnimationSlotTagValue);

    const StringView body[] = {"DefaultSlot", "UpperBody"};
    const StringView face[] = {"Face", "DefaultSlot"};
    REQUIRE((scene.Add(body) && scene.Add(face)));
    LevelNodeTagSink used(scene.env.allocator);
    REQUIRE((scene.Collect(used) && used.Tags().Size() == 4));
    const StringView expected[] = {"DefaultSlot", "Face", NoAnimationSlotTagValue, "UpperBody"};
    for (usize index = 0; index < used.Tags().Size(); ++index) {
        CHECK(used.Tags()[index].key.View() == AnimationSlotLayerTagKey);
        CHECK(used.Tags()[index].value.View() == expected[index]);
    }
}

} // namespace rocks::test::skeletal_mesh_slot_tags_tests_file

#endif
