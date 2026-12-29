#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/SkeletonSlots.h"
#include "../Private/Slots/AnimationSlotUseSearch.h"
#include "AnimationCompositionEditsTestBench.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationGraphModule.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.h>
#include <AnimationGraphTools/AnimationGraphTypeHooks.h>
#include <AnimationTools/AnimationSlotGroupDraft.h>
#include <AnimationTools/AnimationSlotTag.h>
#include <AssetDatabase/AssetIndexWatch.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Platform/File.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabAsset.h>
#include <Prefab/PrefabModule.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 슬롯을 쓰는 에셋을 찾는 것의 시험이다(Docs/Design/AnimationComposition 13.17.5절).
namespace animation_slot_use_search_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_edits_test_support;
using asset_fixture::EditableAsset;

constexpr uint64 KickId = ExtraId;
constexpr uint64 GraphId = ExtraId + 1;
constexpr uint64 SkeletalPrefabId = ExtraId + 2;
constexpr uint64 OuterPrefabId = ExtraId + 3;
constexpr uint64 PropPrefabId = ExtraId + 4;
constexpr uint64 FirstLevelId = ExtraId + 5;
// 읽을 시험 에셋의 상한이다.
constexpr usize MaxAssetBytes = usize{1} << 20;

// 레벨 대신 쓰는 에셋이 내는 태그와 의존이다. EditableAsset::level의 비트다.
enum LevelContent : int32 {
    HasMesh = 1,
    HasNoLayer = 2,
    HasUpperLayer = 4,
    HasProp = 8,
    PlacesOuterPrefab = 16,
    PlacesPropPrefab = 32,
    HasUnknownType = 64,
};

Result<void> AddTypeTag(AssetTagSink& sink, StringView key, const TypeId& type) noexcept {
    char storage[40];
    FixedStringBuilder text{Span<char>(storage)};
    auto done = text.TryAppendFormat("{}", type);
    return done ? sink.Add(key, text.View()) : Move(done);
}

Result<int32> LevelBits(const AssetTypeHookContext& context) noexcept {
    auto borrowed = context.registry.Resolve<EditableAsset>(context.access, context.object);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<EditableAsset*>::Failure(borrowed.Error());
    return value ? Result<int32>::Success(value.Value()->level)
                 : Result<int32>::Failure(value.Error());
}

Result<void> LevelTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    const auto bits = LevelBits(context);
    auto done = bits ? sink.Add(LevelObjectsTagKey, "1") : Result<void>::Failure(bits.Error());
    if (done && (bits.Value() & HasMesh) != 0) {
        done = AddTypeTag(sink, LevelBodyTypeTagKey, ObjectTypeIdOf<SkeletalMeshComponent>());
    }

    if (done && (bits.Value() & HasProp) != 0) {
        done = AddTypeTag(sink, LevelBodyTypeTagKey, ObjectTypeIdOf<StaticMeshComponent>());
    }

    // 불러오지 않은 플러그인의 타입이다.
    if (done && (bits.Value() & HasUnknownType) != 0) {
        done = AddTypeTag(sink, LevelBodyTypeTagKey, TypeId{0x7777, 0x7777});
    }

    if (done && (bits.Value() & HasNoLayer) != 0) {
        done = sink.Add(AnimationSlotLayerTagKey, NoAnimationSlotTagValue);
    }

    // 이름은 대소문자를 가리지 않는다.
    return done && (bits.Value() & HasUpperLayer) != 0
               ? sink.Add(AnimationSlotLayerTagKey, "upperBODY")
               : Move(done);
}

Result<void> LevelDependencies(const AssetTypeHookContext& context,
                               AssetDependencySink& sink) noexcept {
    const auto bits = LevelBits(context);
    auto done = bits ? Result<void>::Success() : Result<void>::Failure(bits.Error());
    if (done && (bits.Value() & PlacesOuterPrefab) != 0) {
        done = sink.Add(FixedId(OuterPrefabId));
    }

    return done && (bits.Value() & PlacesPropPrefab) != 0 ? sink.Add(FixedId(PropPrefabId))
                                                          : Move(done);
}

Result<void> PrefabTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (context.asset == FixedId(SkeletalPrefabId)) {
        return AddTypeTag(sink, PrefabBodyTypeTagKey, ObjectTypeIdOf<SkeletalMeshComponent>());
    }

    return context.asset == FixedId(PropPrefabId)
               ? AddTypeTag(sink, PrefabBodyTypeTagKey, ObjectTypeIdOf<StaticMeshComponent>())
               : Result<void>::Success();
}

Result<void> PrefabDependencies(const AssetTypeHookContext& context,
                                AssetDependencySink& sink) noexcept {
    return context.asset == FixedId(OuterPrefabId) ? sink.Add(FixedId(SkeletalPrefabId))
                                                   : Result<void>::Success();
}

// 컴포지션 Attack(DefaultSlot과 UpperBody)이 열려 있는 장면이다. 스켈레톤에는 FaceGroup의 Face도
// 있다.
struct UsesBench : CompositionBench {
    UsesBench() noexcept {
        ready = ready && RegisterAnimationGraphTypes(env.modules).IsOk() &&
                RegisterAnimationGraphTypeHooks(nullptr, assets.hooks, hooks).IsOk();
    }

    // 지금 스켈레톤의 슬롯에 edit(초안)를 한 것으로 찾는다. edit는 bool을 준다.
    template <class Edit>
    bool Find(Edit&& edit) noexcept {
        Array<AnimationSlotGroup> groups(env.allocator);
        AnimationSlotGroupDraft before(env.allocator);
        AnimationSlotGroupDraft after(env.allocator);
        return ReadSkeletonSlots(Packages(), Asset(SkeletonId), groups) &&
               before.Read(groups.View(), env.names) && after.CopyFrom(before) && edit(after) &&
               FindAnimationSlotUses(Packages(), Asset(SkeletonId), before, after, uses);
    }

    bool Lose(StringView slot) noexcept {
        return Find([&](AnimationSlotGroupDraft& draft) noexcept {
            const auto place = draft.FindSlot(N(slot));
            return place && draft.RemoveSlot(place->group, place->slot).IsOk();
        });
    }

    bool MoveTo(StringView slot, StringView group) noexcept {
        return Find([&](AnimationSlotGroupDraft& draft) noexcept {
            const auto place = draft.FindSlot(N(slot));
            const auto target = draft.FindGroup(N(group));
            return place && target && draft.MoveSlot(place->group, place->slot, *target).IsOk();
        });
    }

    bool IsUser(uint64 id, AnimationSlotUseReason reason) const noexcept {
        for (const AnimationSlotUse& use : uses.users) {
            if (use.asset == FixedId(id)) {
                return use.reason == reason;
            }
        }

        return false;
    }

    // 트랙마다 슬롯 하나인 컴포지션을 만든다.
    bool MakeComposition(StringView path, uint64 id, uint64 skeleton,
                         Span<const StringView> slots) noexcept {
        return Create<AnimationComposition>(path, id) &&
               Change<AnimationComposition>(Asset(id), [&](AnimationComposition& target) noexcept {
                   for (const StringView slot : slots) {
                       AnimationCompositionSlotTrack track(target.slotTracks.GetAllocator());
                       track.slot = N(slot);
                       if (!target.slotTracks.TryPushBack(Move(track))) {
                           return false;
                       }
                   }

                   return Packages()
                       .Registry()
                       .SetReference(Packages().Access(), Asset(id), target.skeleton,
                                     Asset(skeleton))
                       .IsOk();
               });
    }

    bool SaveAndClose(uint64 id) noexcept {
        return Save(id) && Packages().Close(FixedId(id)).IsOk();
    }

    // 슬롯 노드 하나가 하위 그래프에 있는 그래프다. slot이 비면 읽을 수 없는 속성이다.
    bool MakeGraph(StringView path, uint64 id, StringView slot) noexcept {
        Array<uint8> bytes(env.allocator);
        if (slot.IsEmpty()) {
            if (!bytes.TryPushBack(uint8{0xff})) {
                return false;
            }
        } else {
            nodegraph::NodePropertyWriter writer(
                env.allocator, GeneratedType<AnimationSlotNodeProperties>::Schema());
            if (!writer.WriteText("slot", slot)) {
                return false;
            }

            auto written = writer.Finish();
            if (!written) {
                return false;
            }

            bytes = Move(written.Value());
        }

        return Create<AnimationGraph>(path, id) &&
               Change<AnimationGraph>(Asset(id), [&](AnimationGraph& graph) noexcept {
                   Allocator& allocator = graph.document.graphs.GetAllocator();
                   nodegraph::Graph main(allocator);
                   main.id = Guid{1, 1};
                   graph.document.mainGraph = main.id;
                   nodegraph::Graph inner(allocator);
                   inner.id = Guid{1, 2};
                   inner.role = nodegraph::GraphRole::Collapsed;
                   nodegraph::GraphNode node(allocator);
                   node.id = Guid{1, 3};
                   node.type = N(AnimationSlotNodeKey);
                   return node.properties.bytes.TryAppend(bytes.View()) &&
                          inner.nodes.TryPushBack(Move(node)) &&
                          graph.document.graphs.TryPushBack(Move(main)) &&
                          graph.document.graphs.TryPushBack(Move(inner)) &&
                          Packages()
                              .Registry()
                              .SetReference(Packages().Access(), Asset(id), graph.skeleton,
                                            Asset(SkeletonId))
                              .IsOk();
               });
    }

    // 밖에서 바꾸거나 더한 파일을 색인이 다시 읽게 한다.
    bool NoteFile(StringView file) noexcept {
        const uint64 seen = assets.session.Revision();
        if (!assets.gameSource.Push(platform::DirectoryChangeKind::Added, file)) {
            return false;
        }

        // 읽을 수 없는 파일은 쓰는 중일 수 있어 크기와 시각이 그대로인지 한 번 더 본다.
        assets.session.Tick();
        assets.clock.Advance(AssetWatchStableTicks);
        assets.session.Tick();
        return assets.session.Revision() != seen;
    }

    // 여기서부터 저장하는 에셋에는 태그가 없다.
    void StopTags() noexcept {
        hooks.Clear();
    }

    AnimationSlotUses uses{env.allocator};
};

TEST(EditorAnimation_SlotUsesInOpenAndClosedAssets) {
    UsesBench bench;
    REQUIRE(bench.ready);
    const StringView upper[] = {"upperbody"};
    const StringView face[] = {"Face"};
    // 이름은 대소문자를 가리지 않고, 다른 스켈레톤의 같은 이름은 보지 않는다.
    REQUIRE(
        bench.MakeComposition("/Game/Kick", KickId, SkeletonId, Span<const StringView>(upper)) &&
        bench.SaveAndClose(KickId));
    REQUIRE(bench.MakeComposition("/Game/Trot", KickId + 1, OtherSkeletonId,
                                  Span<const StringView>(upper)) &&
            bench.SaveAndClose(KickId + 1));
    // 아직 저장한 적이 없다.
    REQUIRE(
        bench.MakeComposition("/Game/Smile", KickId + 2, SkeletonId, Span<const StringView>(face)));

    REQUIRE(bench.Lose("UpperBody"));
    CHECK(bench.uses.changes.Size() == 1 && bench.uses.users.Size() == 2);
    CHECK(bench.IsUser(CompositionId, AnimationSlotUseReason::Content) &&
          bench.IsUser(KickId, AnimationSlotUseReason::Content));
    CHECK(bench.uses.uncheckedAssets.IsEmpty() && bench.uses.splitCompositions.IsEmpty());

    REQUIRE(bench.Lose("Face"));
    CHECK(bench.uses.users.Size() == 1 &&
          bench.IsUser(KickId + 2, AnimationSlotUseReason::Content));

    // 고친 것이 없으면 찾지 않는다.
    REQUIRE(bench.Find([](AnimationSlotGroupDraft&) noexcept { return true; }));
    CHECK(bench.uses.changes.IsEmpty() && bench.uses.users.IsEmpty());
}

TEST(EditorAnimation_SlotUsesKeepTheSavedFile) {
    UsesBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        composition.slotTracks[1].slot = bench.N("Face");
        return true;
    }));
    REQUIRE(bench.Packages().MarkDirty(FixedId(CompositionId)));

    // 지금은 쓰지 않지만 저장된 파일이 쓴다. 새로 쓰는 것은 저장하지 않아도 찾는다.
    REQUIRE(bench.Lose("UpperBody"));
    CHECK(bench.uses.users.Size() == 1 &&
          bench.IsUser(CompositionId, AnimationSlotUseReason::SavedFile));
    REQUIRE(bench.Lose("Face"));
    CHECK(bench.uses.users.Size() == 1 &&
          bench.IsUser(CompositionId, AnimationSlotUseReason::Content));

    REQUIRE(bench.Save(CompositionId) && bench.Lose("UpperBody"));
    CHECK(bench.uses.users.IsEmpty() && bench.uses.uncheckedAssets.IsEmpty());
}

TEST(EditorAnimation_SlotUsesInGraphs) {
    UsesBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.MakeGraph("/Game/Hero_Graph", GraphId, "Face") && bench.Save(GraphId));
    REQUIRE(bench.Lose("Face"));
    CHECK(bench.uses.users.Size() == 1 && bench.IsUser(GraphId, AnimationSlotUseReason::Content) &&
          bench.uses.users[0].type == ObjectTypeIdOf<AnimationGraph>());
    REQUIRE(bench.Packages().Close(FixedId(GraphId)) && bench.Lose("Face"));
    CHECK(bench.uses.users.Size() == 1 && bench.IsUser(GraphId, AnimationSlotUseReason::Content));

    // 읽을 수 없는 노드가 있으면 쓰는지 모른다. 그룹만 옮기는 데는 상관없다.
    REQUIRE(bench.MakeGraph("/Game/Broken_Graph", GraphId + 1, StringView()) &&
            bench.Save(GraphId + 1));
    for (int32 pass = 0; pass < 2; ++pass) {
        REQUIRE(bench.Lose("UpperBody"));
        CHECK(bench.uses.uncheckedAssets.Size() == 1 &&
              bench.uses.uncheckedAssets[0] == FixedId(GraphId + 1));
        REQUIRE(bench.MoveTo("Face", "DefaultGroup"));
        CHECK(bench.uses.uncheckedAssets.IsEmpty() && bench.uses.users.IsEmpty());
        REQUIRE((pass > 0 || bench.Packages().Close(FixedId(GraphId + 1))));
    }
}

TEST(EditorAnimation_SlotUsesWithoutTags) {
    UsesBench bench;
    REQUIRE(bench.ready);
    bench.StopTags();
    const StringView face[] = {"Face"};
    REQUIRE(bench.MakeComposition("/Game/Kick", KickId, SkeletonId, Span<const StringView>(face)) &&
            bench.Save(KickId));
    // 열려 있으면 태그가 없어도 안다.
    REQUIRE(bench.Lose("Face"));
    CHECK(bench.uses.users.Size() == 1 && bench.uses.uncheckedAssets.IsEmpty());

    REQUIRE(bench.Packages().Close(FixedId(KickId)) && bench.Lose("Face"));
    CHECK(bench.uses.users.IsEmpty() && bench.uses.uncheckedAssets.Size() == 1 &&
          bench.uses.uncheckedAssets[0] == FixedId(KickId));
    // 옮기면 갈릴 수도 있다.
    REQUIRE(bench.MoveTo("Face", "DefaultGroup"));
    CHECK(bench.uses.uncheckedAssets.Size() == 1);
}

TEST(EditorAnimation_SlotUsesFindSplitCompositions) {
    UsesBench bench;
    REQUIRE(bench.ready);
    const StringView upper[] = {"UpperBody"};
    REQUIRE(
        bench.MakeComposition("/Game/Kick", KickId, SkeletonId, Span<const StringView>(upper)) &&
        bench.SaveAndClose(KickId));
    // 슬롯이 하나면 갈리지 않는다. 옮기는 것은 쓰는 것을 막지 않는다.
    REQUIRE(bench.MoveTo("UpperBody", "FaceGroup"));
    REQUIRE(bench.uses.splitCompositions.Size() == 1);
    CHECK(bench.uses.splitCompositions[0] == FixedId(CompositionId) && bench.uses.users.IsEmpty());
    REQUIRE(bench.uses.changes.Size() == 1);
    CHECK(!bench.uses.changes[0].isLost && bench.uses.changes[0].to == bench.N("FaceGroup"));

    REQUIRE(bench.MakeComposition("/Game/Punch", KickId + 1, SkeletonId, {}) &&
            bench.Change<AnimationComposition>(bench.Asset(KickId + 1),
                                               [&](AnimationComposition& target) noexcept {
                                                   return bench.FillComposition(target, KickId + 1);
                                               }) &&
            bench.SaveAndClose(KickId + 1) && bench.MoveTo("UpperBody", "FaceGroup"));
    CHECK(bench.uses.splitCompositions.Size() == 2);

    // 이미 갈린 것을 모으거나 더 옮기는 것은 새로 가르는 것이 아니다.
    REQUIRE(bench.Change<Skeleton>(bench.Asset(SkeletonId), [&](Skeleton& skeleton) noexcept {
        return skeleton.slotGroups[0].slots.TryRemoveAt(1) &&
               skeleton.slotGroups[1].slots.TryPushBack(bench.N("UpperBody"));
    }));
    REQUIRE(bench.MoveTo("DefaultSlot", "FaceGroup"));
    CHECK(bench.uses.changes.Size() == 1 && bench.uses.splitCompositions.IsEmpty());
}

TEST(EditorAnimation_SlotUsesInLevelsAndPrefabs) {
    UsesBench bench;
    REQUIRE((bench.ready && RegisterWorldIntegrationTypes(bench.env.modules) &&
             RegisterPrefabTypes(bench.env.modules)));
    AssetTypeHooks level;
    level.tags = &LevelTags;
    level.buildDependencies = &LevelDependencies;
    AssetTypeHooks prefab;
    prefab.tags = &PrefabTags;
    prefab.buildDependencies = &PrefabDependencies;
    auto levelHooks = bench.assets.hooks.Register(ObjectTypeIdOf<EditableAsset>(), level);
    auto prefabHooks = bench.assets.hooks.Register(ObjectTypeIdOf<PrefabAsset>(), prefab);
    REQUIRE(levelHooks && prefabHooks);

    // 담은 prefab이 색인에서 먼저 오도록 이름을 정한다.
    const auto addPrefab = [&](StringView path, uint64 id) noexcept {
        return bench.Create<PrefabAsset>(path, id) && bench.SaveAndClose(id);
    };
    REQUIRE(addPrefab("/Game/Prefabs/Z_Hero", SkeletalPrefabId) &&
            addPrefab("/Game/Prefabs/A_Squad", OuterPrefabId) &&
            addPrefab("/Game/Prefabs/Crate", PropPrefabId));
    const auto addLevel = [&](StringView path, uint64 at, int32 content) noexcept {
        const uint64 id = FirstLevelId + at;
        return bench.Create<EditableAsset>(path, id) &&
               bench.Change<EditableAsset>(bench.Asset(id),
                                           [&](EditableAsset& asset) noexcept {
                                               asset.level = content;
                                               return true;
                                           }) &&
               bench.SaveAndClose(id);
    };
    REQUIRE(addLevel("/Game/Levels/Uses", 0, HasMesh | HasNoLayer | HasUpperLayer) &&
            addLevel("/Game/Levels/Free", 1, HasMesh | HasNoLayer) &&
            addLevel("/Game/Levels/Old", 2, HasMesh) &&
            addLevel("/Game/Levels/Props", 3, HasProp | PlacesPropPrefab) &&
            addLevel("/Game/Levels/Squad", 4, PlacesOuterPrefab) &&
            addLevel("/Game/Levels/Plugin", 5, HasUnknownType));

    REQUIRE(bench.Lose("UpperBody"));
    REQUIRE(bench.uses.levels.Size() == 1);
    CHECK(bench.uses.levels[0] == FixedId(FirstLevelId));
    CHECK(bench.uses.uncheckedLevels == 3 && bench.uses.uncheckedPrefabs == 2);
    // 옮기는 것은 레벨에 영향이 없다.
    REQUIRE(bench.MoveTo("UpperBody", "FaceGroup"));
    CHECK(bench.uses.levels.IsEmpty() && bench.uses.uncheckedLevels == 0 &&
          bench.uses.uncheckedPrefabs == 0);
}

// 손상된 파일은 무슨 에셋인지 모르므로 센다. 쓰지 않는 것으로 보지 않는다.
TEST(EditorAnimation_SlotUsesCountDamagedFiles) {
    UsesBench bench;
    REQUIRE(bench.ready);
    const StringView face[] = {"Face"};
    REQUIRE(bench.MakeComposition("/Game/Kick", KickId, SkeletonId, Span<const StringView>(face)) &&
            bench.SaveAndClose(KickId) && bench.Lose("Face"));
    CHECK(bench.uses.users.Size() == 1 && bench.uses.uncheckedFiles == 0);

    REQUIRE(bench.assets.WriteText(bench.assets.project.Root(), "Content/Kick.rasset",
                                   "not a package"));
    REQUIRE(bench.NoteFile("Kick.rasset") && bench.Lose("Face"));
    CHECK(bench.uses.users.IsEmpty() && bench.uses.uncheckedFiles == 1);
    // 갈리는 컴포지션일 수도 있다.
    REQUIRE(bench.MoveTo("Face", "DefaultGroup"));
    CHECK(bench.uses.uncheckedFiles == 1);
}

// 같은 id의 파일이 둘이면 한 번만 적고, 쓰지 않는 슬롯도 알 수 없는 것으로 본다.
TEST(EditorAnimation_SlotUsesInRepeatedAssets) {
    UsesBench bench;
    REQUIRE(bench.ready);
    const StringView face[] = {"Face"};
    REQUIRE(bench.MakeComposition("/Game/Kick", KickId, SkeletonId, Span<const StringView>(face)) &&
            bench.SaveAndClose(KickId));
    Array<uint8> bytes(bench.env.allocator);
    bool exists = false;
    const String source = bench.assets.ContentPath("Kick.rasset");
    REQUIRE((ReadWholeFile(platform::PhysicalFileSystem(), source.View(), MaxAssetBytes, bytes,
                           exists) &&
             exists));
    REQUIRE((asset_database_test::WriteContentFile(bench.env.allocator, bench.assets.project,
                                                   "Copy.rasset", bytes.View()) &&
             bench.NoteFile("Copy.rasset")));

    REQUIRE(bench.Lose("Face"));
    CHECK(bench.uses.users.Size() == 1 && bench.uses.uncheckedAssets.IsEmpty() &&
          bench.uses.uncheckedFiles == 0);
    REQUIRE(bench.Lose("UpperBody"));
    CHECK(bench.uses.uncheckedAssets.Size() == 1 &&
          bench.uses.uncheckedAssets[0] == FixedId(KickId));
}

TEST(EditorAnimation_SlotUsesNeedTheIndex) {
    UsesBench bench;
    REQUIRE((bench.ready && bench.Lose("UpperBody")));
    EditorPackageSet closed(bench.env.allocator, EditorPackageSetConfig{});
    const AnimationSlotGroupDraft none(bench.env.allocator);
    const auto found =
        FindAnimationSlotUses(closed, bench.Asset(SkeletonId), none, none, bench.uses);
    CHECK((!found && found.Error() == ErrorCode::NotReady && bench.uses.changes.IsEmpty()));
}

} // namespace animation_slot_use_search_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
