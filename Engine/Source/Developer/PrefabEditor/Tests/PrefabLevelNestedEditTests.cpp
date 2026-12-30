#include <PrefabEditor/PrefabNestedEdit.h>
#include <PrefabEditor/PrefabRebase.h>
#include "PrefabLayeredTestScene.h"

// 레벨 배치 인스턴스의 추가 중첩 더하기·빼기 시험이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절
// B9 1 PF8b2b): 세션 함수와 같은 몸통으로 편입한 레벨의 추적 인스턴스를 층 원형으로 다시 spawn하고
// 레벨 행(다른 Actor의 참조)을 다시 잇는다. 되돌리기는 RespawnPrefabPlacementInstance다. 공용
// 장면은 PrefabLayeredTestScene.h다.
namespace rocks::prefab_placement_test::level_nested_edit_file {

using namespace layered_test;
using world_fixture::PrefabLinkActor;

namespace {

ObjectHandle LevelStrongOf(World& world, ObjectHandle link) noexcept {
    return TargetsOf(world, link).strong;
}

// 레벨 인스턴스 편집 입력이다(save 편집 World sync).
PrefabLevelInstanceEditInput LevelInput(SaveScene& save, PrefabInstanceId instance,
                                        Array<PrefabOverrideIssue>* issues = nullptr) noexcept {
    PrefabLevelInstanceEditInput input;
    input.sync = save.side.sync.Get();
    input.instance = instance;
    input.issues = issues;
    return input;
}

} // namespace

// 더하기·되돌리기·빼기(B9 1): 레벨 인스턴스 I(Pair)에 G(Duo)를 더하면 같은 instanceGuid의 층
// 인스턴스로 다시 spawn되고(층 sub Entity = Derive(I, Derive(G, sub))), 레벨 link strong이 새
// holder로 다시 이어진다. before로 RespawnPrefabPlacementInstance를 부르면 G 없는 원형으로
// 돌아가고, 다시 더한 뒤 G를 빼면 평범한 원형(층 표·층 기준·추가 노드 없음)이다. link는 매번 살아
// 있는 holder다.
TEST(PrefabEditing_LevelInstanceAddedNested) {
    SaveScene save("prefab-level-nested-edit");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    auto placed = save.Place(FirstInstance, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    auto holder = FindPrefabNode(prefabs, placed.Value(), nodes.holder);
    REQUIRE(holder);
    const ObjectHandle link = save.Spawn<PrefabLinkActor>();
    const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
    REQUIRE(WriteReference(allocator, world, link, strongPath, holder.Value(),
                           ValueKind::ObjectReference));

    PrefabInstanceEditState before(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    PrefabInstanceId current;
    PrefabLevelInstanceEditInput input = LevelInput(save, placed.Value(), &issues);
    input.before = &before;
    input.current = &current;
    auto added = AddLevelInstanceAddedNested(input, LayerNode, FixedId(DuoId), LayerAt());
    REQUIRE(added);
    CHECK(current == added.Value());
    CHECK(prefabs.FindInstance(placed.Value()) == nullptr);
    CHECK(issues.IsEmpty());
    {
        const PrefabInstanceRecord* record = prefabs.FindInstance(added.Value());
        REQUIRE(record != nullptr);
        CHECK(record->instanceGuid == FirstInstance);
        CHECK(record->asset == FixedId(PairId));
        REQUIRE(record->archetype->LayeredNested().Size() == 1);
        CHECK(record->archetype->LayeredNested()[0].node == LayerNode);
        CHECK(record->overrides.added.Size() == 1);
    }

    REQUIRE(before.archetype.Get() != nullptr);
    CHECK(before.archetype->LayeredNested().IsEmpty());
    auto layerSub = LayerNodeOf(prefabs, added.Value(), nodes.sub);
    REQUIRE(layerSub);
    CHECK(EntityOf(world, layerSub.Value()) ==
          DerivePrefabEntityId(FirstInstance, DerivePrefabEntityId(LayerNode, nodes.sub)));
    auto addedHolder = FindPrefabNode(prefabs, added.Value(), nodes.holder);
    REQUIRE(addedHolder);
    CHECK(LevelStrongOf(world, link) == addedHolder.Value());

    // undo — 레벨 되돌리기(16.20절)가 층 원형 state를 받는다.
    PrefabRebaseResult undo(allocator);
    REQUIRE(RespawnPrefabPlacementInstance(*save.side.sync, {}, added.Value(), before, {}, undo));
    CHECK(undo.rebased);
    REQUIRE(undo.current.IsValid());
    {
        const PrefabInstanceRecord* record = prefabs.FindInstance(undo.current);
        REQUIRE(record != nullptr);
        CHECK(record->archetype->LayeredNested().IsEmpty());
        CHECK(record->overrides.added.IsEmpty());
        auto undoneHolder = FindPrefabNode(prefabs, undo.current, nodes.holder);
        REQUIRE(undoneHolder);
        CHECK(LevelStrongOf(world, link) == undoneHolder.Value());
    }

    // 다시 더한 뒤 빼기.
    PrefabLevelInstanceEditInput again = LevelInput(save, undo.current, &issues);
    auto readded = AddLevelInstanceAddedNested(again, LayerNode, FixedId(DuoId), LayerAt());
    REQUIRE(readded);
    issues.Clear();
    PrefabLevelInstanceEditInput removeInput = LevelInput(save, readded.Value(), &issues);
    auto removed = RemoveLevelInstanceAddedNested(removeInput, LayerNode);
    REQUIRE(removed);
    const PrefabInstanceRecord* record = prefabs.FindInstance(removed.Value());
    REQUIRE(record != nullptr);
    CHECK(record->instanceGuid == FirstInstance);
    CHECK(record->archetype->LayeredNested().IsEmpty());
    CHECK(record->archetype->LayeredBase().Get() == nullptr);
    CHECK(record->overrides.added.IsEmpty());
    auto removedHolder = FindPrefabNode(prefabs, removed.Value(), nodes.holder);
    REQUIRE(removedHolder);
    CHECK(LevelStrongOf(world, link) == removedHolder.Value());
}

// 거부(B9 1): sync null·prefab 0·세션 원소 InvalidArgument, 없는 G 빼기 NotFound, 없는 인스턴스
// StaleHandle. 모두 인스턴스·current가 그대로다. 레벨 인스턴스에는 순환 검사가 없어 인스턴스 prefab
// 자신을 G로 더해도 된다.
TEST(PrefabEditing_LevelInstanceAddedNestedRejects) {
    SaveScene save("prefab-level-nested-edit-rejects");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    auto placed = save.Place(FirstInstance, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const PrefabInstanceId ids[] = {placed.Value()};
    REQUIRE(save.Save(save.Input(ids)));

    PrefabInstanceId current;
    AssetDiagnostic failure;
    {
        PrefabLevelInstanceEditInput input = LevelInput(save, placed.Value());
        input.sync = nullptr;
        input.current = &current;
        auto added =
            AddLevelInstanceAddedNested(input, LayerNode, FixedId(DuoId), LayerAt(), &failure);
        CHECK(!added && added.Error() == ErrorCode::InvalidArgument);
        CHECK(current == placed.Value());
        CHECK(failure.error == ErrorCode::InvalidArgument);
    }

    {
        PrefabLevelInstanceEditInput input = LevelInput(save, placed.Value());
        auto added = AddLevelInstanceAddedNested(input, LayerNode, AssetId{}, LayerAt());
        CHECK(!added && added.Error() == ErrorCode::InvalidArgument);
        auto removed = RemoveLevelInstanceAddedNested(input, LayerNode);
        CHECK(!removed && removed.Error() == ErrorCode::NotFound);
        CHECK(prefabs.FindInstance(placed.Value()) != nullptr);
        PrefabLevelInstanceEditInput stale = LevelInput(save, PrefabInstanceId{});
        auto missing = AddLevelInstanceAddedNested(stale, LayerNode, FixedId(DuoId), LayerAt());
        CHECK(!missing && missing.Error() == ErrorCode::StaleHandle);
    }

    // 세션 원소는 세션 함수를 쓴다.
    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, OuterId));
    const PrefabInstanceId nested = open.NestedOf(session, FirstInstance);
    REQUIRE(nested.IsValid());
    {
        PrefabEditSession* const sessions[] = {&session};
        PrefabLevelInstanceEditInput input;
        input.sync = open.side.sync.Get();
        input.sessions = sessions;
        input.instance = nested;
        auto added = AddLevelInstanceAddedNested(input, LayerNode, FixedId(DuoId), LayerAt());
        CHECK(!added && added.Error() == ErrorCode::InvalidArgument);
        CHECK(open.side.prefabs->FindInstance(nested) != nullptr);
    }

    // 인스턴스 prefab 자신(Pair)을 G로 더해도 된다(레벨 인스턴스 안 G는 prefab 저장물에 들지
    // 않는다).
    PrefabLevelInstanceEditInput input = LevelInput(save, placed.Value());
    auto self = AddLevelInstanceAddedNested(input, LayerNode, FixedId(PairId), LayerAt());
    REQUIRE(self);
    const PrefabInstanceRecord* record = prefabs.FindInstance(self.Value());
    REQUIRE(record != nullptr);
    REQUIRE(record->archetype->LayeredNested().Size() == 1);
    CHECK(record->archetype->LayeredNested()[0].prefab == FixedId(PairId));
}

} // namespace rocks::prefab_placement_test::level_nested_edit_file
