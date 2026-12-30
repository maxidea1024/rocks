// 슬롯 레이어의 색인 태그 시험이다(Docs/Design/AnimationComposition 13.17.5절): 저장한 레이어
// 기록의 슬롯 이름을 낸다. 이름이 빈 레이어는 내지 않고, 슬롯 칸이 없는 기록은 "읽지 못함"이다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"

#include <AnimationTools/AnimationSlotTag.h>
#include <AssetRuntime/PackageFormat.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <LevelAssetsEditor/LevelNodeTagSink.h>
#include <LevelAssetsEditor/LevelRecordTags.h>
#include <MeshComponentCook/SkeletalMeshSlotTags.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/AnimationSlotLayer.generated.h>
#include <WorldIntegration/Components/AnimationSlotLayer.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

namespace rocks::test::skeletal_mesh_slot_tags_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr uint64 SlotTagsContextHigh = 0x534c4f5454414753ull;

// 기록 안의 객체 참조는 이 시험이 보지 않는다.
Result<uint32> NumberNothing(ObjectHandle, bool, void*) noexcept {
    return Result<uint32>::Success(0);
}

struct SlotTagsScene {
    SlotTagsScene() noexcept : hooks(env.allocator, env.types), tokens(env.allocator) {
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

    // slot을 적은 레이어 기록 하나의 태그를 sink에 모은다. 컴포넌트의 함수로는 줄 수 없는 이름을
    // 볼 때 쓴다: 편집 중에 비워 둔 것과, 저장하는 이름의 상한보다 긴 것이다.
    bool CollectStored(StringView slot, LevelNodeTagSink& sink) noexcept {
        const TypeSchema& schema = GeneratedType<AnimationSlotLayer>::Schema();
        Guid field;
        for (const FieldSchema& each : schema.fields) {
            if (StringView(each.name.Data(), each.name.Size()) == "slot") {
                field = each.id;
            }
        }

        RecordBuilder builder(env.allocator, schema.id, schema.version);
        const Span<const uint8> bytes(reinterpret_cast<const uint8*>(slot.Data()),
                                      slot.ByteCount());
        if (!builder.AddField(field, WireType::String, bytes)) {
            return false;
        }

        auto record = builder.Build();
        return record &&
               CollectLevelRecordTags(env.allocator, hooks, static_cast<uint32>(WireType::Record),
                                      record.Value().View(), sink)
                   .IsOk();
    }

    // slots마다 레이어를 가진 컴포넌트를 놓고, 저장할 때와 같은 기록의 태그를 sink에 모은다.
    bool Collect(Span<const StringView> slots, LevelNodeTagSink& sink) noexcept {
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

        if (!component || !world->With<SkeletalMeshComponent>(
                              component.Value(), [&](SkeletalMeshComponent& value) noexcept {
                                  return value.SetSlotLayers(layers.View());
                              })) {
            return false;
        }

        const ObjectRecordReferences references{&NumberNothing, nullptr};
        auto record = EncodeObjectRecord(env.allocator, world->Objects(), world->Access(),
                                         component.Value(), references);
        return record &&
               CollectLevelRecordTags(env.allocator, hooks, static_cast<uint32>(WireType::Record),
                                      record.Value().View(), sink)
                   .IsOk();
    }

    bool Finish(LevelNodeTagSink& sink) noexcept {
        return FinishLevelRecordTags(env.allocator, hooks, sink).IsOk();
    }

    AssetEnv env;
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> tokens;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

TEST(SkeletalMeshSlotTags_NameTheSlots) {
    SlotTagsScene scene;
    REQUIRE(scene.ready);

    // 레이어가 없거나 슬롯을 정하지 않은 컴포넌트다.
    LevelNodeTagSink empty(scene.env.allocator);
    REQUIRE((scene.Collect({}, empty) && scene.CollectStored("", empty)));
    CHECK(empty.Tags().IsEmpty());
    REQUIRE((scene.Finish(empty) && empty.Tags().Size() == 1));
    CHECK(empty.Tags()[0].key.View() == AnimationSlotLayerTagKey &&
          empty.Tags()[0].value.View() == NoAnimationSlotTagValue);

    const StringView body[] = {"DefaultSlot", "UpperBody"};
    const StringView face[] = {"Face", "DefaultSlot"};
    LevelNodeTagSink used(scene.env.allocator);
    REQUIRE((scene.Collect(body, used) && scene.Collect(face, used) && scene.Finish(used)));
    const StringView expected[] = {"DefaultSlot", "Face", "UpperBody"};
    REQUIRE(used.Tags().Size() == 3);
    for (usize index = 0; index < used.Tags().Size(); ++index) {
        CHECK(used.Tags()[index].key.View() == AnimationSlotLayerTagKey);
        CHECK(used.Tags()[index].value.View() == expected[index]);
    }
}

TEST(SkeletalMeshSlotTags_OldRecordsAreUnreadable) {
    SlotTagsScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    const TypeSchema& schema = GeneratedType<AnimationSlotLayer>::Schema();
    RecordBuilder builder(allocator, schema.id, schema.version + 1);
    auto record = builder.Build();
    REQUIRE(record);
    LevelNodeTagSink sink(allocator);
    REQUIRE(CollectLevelRecordTags(allocator, scene.hooks, static_cast<uint32>(WireType::Record),
                                   record.Value().View(), sink));
    REQUIRE((scene.Finish(sink) && sink.Tags().Size() == 2));
    CHECK(sink.Tags()[0].key.View() == AnimationSlotLayerTagKey &&
          sink.Tags()[0].value.View() == NoAnimationSlotTagValue);
    CHECK(sink.Tags()[1].key.View() == AnimationSlotUnreadableTagKey &&
          sink.Tags()[1].value.View() == LevelRecordUnreadableTagValue);
}

// 태그에 담을 수 없게 긴 이름은 저장을 막지 않고 "읽지 못함"으로 남는다. 상한까지는 그대로 낸다.
TEST(SkeletalMeshSlotTags_LongNamesAreUnreadable) {
    SlotTagsScene scene;
    REQUIRE(scene.ready);
    String longest(scene.env.allocator);
    while (longest.View().ByteCount() < PackageMaxStringBytes) {
        REQUIRE(longest.TryAppend("s"));
    }

    LevelNodeTagSink kept(scene.env.allocator);
    REQUIRE((scene.CollectStored(longest.View(), kept) && kept.Tags().Size() == 1));
    CHECK(kept.Tags()[0].value.View() == longest.View());

    String tooLong(scene.env.allocator);
    REQUIRE((tooLong.TryAssign(longest.View()) && tooLong.TryAppend("s")));
    LevelNodeTagSink sink(scene.env.allocator);
    REQUIRE((scene.CollectStored(tooLong.View(), sink) && scene.CollectStored("Face", sink) &&
             scene.Finish(sink) && sink.Tags().Size() == 2));
    CHECK(sink.Tags()[0].key.View() == AnimationSlotLayerTagKey &&
          sink.Tags()[0].value.View() == "Face");
    CHECK(sink.Tags()[1].key.View() == AnimationSlotUnreadableTagKey);
}

} // namespace rocks::test::skeletal_mesh_slot_tags_tests_file

#endif
