#include "PrefabAppliedTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>

// Apply to source 마무리 시험이다(Docs/Design/Prefab/19-Pf7c2Apply.ko.md 16.29.12절 PF7c2c):
// 인스턴스 I에서 고른 항목을 ApplyPrefabInstance로 원형 P에 올리면 P가 저장되고 원 World의 I·I2가
// 새 원형으로 전파되며 올린 항목의 명시 표지가 지워진다. 입력이 어긋나거나 열기·저장이 실패하면
// P·I는 그대로다.
namespace rocks::prefab_placement_test::apply_finish_file {

using namespace applied_test;

namespace {

// 두 단계 중첩 시험의 Holder 인스턴스와 그 높이다.
constexpr Guid DeepHolderInstance{0x41504448ull, 1};
constexpr double DeepHolderZ = 300.0;

} // namespace

// 본문 값: keeper.value가 P' 원형 값이 되어 I2에 전파되고, I의 Instance 범위 값(probe
// instanceOnly)은 I에 남는다(I2는 원형 값 0).
TEST(PrefabApply_BodyValue) {
    AppliedScene scene("prefab-apply-body-value");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    const ObjectHandle probe = AppliedComponentOf<CommandProbeComponent>(
        scene.save.scene.env.allocator, world, scene.Node(scene.instance, scene.keeper));
    REQUIRE(world.With<CommandProbeComponent>(probe, [](CommandProbeComponent& value) noexcept {
        value.instanceOnly = InstanceOnlyValue;
    }));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    CHECK(result.saved);
    CHECK(result.written);
    const PrefabInstanceId first = AppliedCurrent(result, scene.instance);
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(first == result.current);
    CHECK(AppliedValueOf(world, scene.Node(other, scene.keeper)) == EditedValue);
    CHECK(AppliedValueOf(world, scene.Node(first, scene.keeper)) == EditedValue);
    CHECK(AppliedInstanceOnlyOf(world, AppliedComponentOf<CommandProbeComponent>(
                                           scene.save.scene.env.allocator, world,
                                           scene.Node(first, scene.keeper))) == InstanceOnlyValue);
    CHECK(AppliedInstanceOnlyOf(world, AppliedComponentOf<CommandProbeComponent>(
                                           scene.save.scene.env.allocator, world,
                                           scene.Node(other, scene.keeper))) == 0);
}

// 본문 key: I keeper markers에 더한 key가 P'에 들어가 I2에 보인다.
TEST(PrefabApply_BodyKeys) {
    AppliedScene scene("prefab-apply-body-keys");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(AppliedAddMarker(world, scene.Node(scene.instance, scene.keeper), AppliedMarker));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(AppliedHasMarker(world, scene.Node(other, scene.keeper), AppliedMarker));
}

// 본문 추가 Component: 같은 NodeGuid의 P' 노드가 되고, I는 흡수해 다음 수집에 추가 항목이 없다.
TEST(PrefabApply_BodyAddedComponentKeepsNodeGuid) {
    AppliedScene scene("prefab-apply-body-added-component");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    auto added = world.AddComponent<SaveComponent>(scene.Node(scene.instance, scene.keeper));
    REQUIRE(added);
    auto node = scene.save.side.sync->NodeGuid(added.Value());
    REQUIRE(node);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    auto resolved = scene.save.Archetype(OuterId);
    REQUIRE(resolved);
    CHECK(resolved.Value().archetype->FindNode(node.Value()));
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(!AppliedComponentOf<SaveComponent>(scene.save.scene.env.allocator, world,
                                             scene.Node(other, scene.keeper))
               .IsNull());
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.added.IsEmpty());
}

// 본문 추가 Actor: 최상위 추가 Actor가 P' root가 되고 I·I2 모두 그 root를 가진다.
TEST(PrefabApply_BodyAddedActor) {
    AppliedScene scene("prefab-apply-body-added-actor");
    REQUIRE(scene.Build());
    scene.fill.roots[0] = scene.save.Spawn<SaveActor>();
    scene.fill.rootCount = 1;
    auto node = scene.save.side.sync->NodeGuid(scene.fill.roots[0]);
    REQUIRE(node);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    scene.fill.rootCount = 0;
    auto resolved = scene.save.Archetype(OuterId);
    REQUIRE(resolved);
    CHECK(resolved.Value().archetype->FindNode(node.Value()));
    CHECK(!scene.Node(result.current, node.Value()).IsNull());
    CHECK(!scene.Node(AppliedCurrent(result, scene.second), node.Value()).IsNull());
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.added.IsEmpty());
}

// 본문 삭제: 지운 노드가 P'에서 빠지고 I의 삭제 항목이 다음 수집에서 빠진다(3.7절 목적 달성).
TEST(PrefabApply_BodyRemovedNode) {
    AppliedScene scene("prefab-apply-body-removed");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(world.DestroyActor(scene.Node(scene.instance, scene.doomed)));
    REQUIRE(world.Settle());
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    auto resolved = scene.save.Archetype(OuterId);
    REQUIRE(resolved);
    CHECK(!resolved.Value().archetype->FindNode(scene.doomed));
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(!FindPrefabNode(*scene.save.side.prefabs, other, scene.doomed));
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.removed.IsEmpty());
}

// 고른 항목만: keeper.value만 고르면 삭제는 I에 남고 P'에는 doomed가 그대로다.
TEST(PrefabApply_SelectedEntriesOnly) {
    AppliedScene scene("prefab-apply-selected-only");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    REQUIRE(world.DestroyActor(scene.Node(scene.instance, scene.doomed)));
    REQUIRE(world.Settle());
    REQUIRE(scene.Plan());
    const usize value =
        AppliedValueAt(scene.plan.set, scene.keeper, FieldOf<PrefabOverrideActor>("value"));
    REQUIRE(value < scene.plan.set.values.Size());
    REQUIRE(!scene.plan.set.removed.IsEmpty());
    const PrefabOverrideEntryRef picked[] = {{Kind::Value, static_cast<uint32>(value)}};
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, picked));
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(AppliedValueOf(world, scene.Node(other, scene.keeper)) == EditedValue);
    CHECK(FindPrefabNode(*scene.save.side.prefabs, other, scene.doomed));
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.removed.Size() == 1);
    CHECK(next.overrides.values.IsEmpty());
}

// 중첩 노드 값: N holder score가 P' nested[0].overrides에 들어가 I2 중첩 holder에 보인다.
TEST(PrefabApply_NestedNodeValueGoesToNestedOverrides) {
    AppliedScene scene("prefab-apply-nested-value");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(SetScore(world, scene.NestedNode(scene.instance, scene.nodes.holder), NestedScore));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    const PrefabAsset* asset = scene.save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->nested.Size() == 1);
    CHECK(!asset->nested[0].overrides.values.IsEmpty());
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(ScoreOf(world, scene.NestedNode(other, scene.nodes.holder)) == NestedScore);
}

// 본문 → 중첩 참조: 본문 추가 Component의 N 노드(O_N의 추가 part) 참조가 P' 행이 되고 I2에서도
// 그 노드를 가리킨다.
TEST(PrefabApply_BodyToNestedReference) {
    AppliedScene scene("prefab-apply-body-to-nested");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    auto added = world.AddComponent<SaveComponent>(scene.Node(scene.instance, scene.keeper));
    REQUIRE(added);
    const ObjectHandle part = scene.NestedNode(scene.instance, NestedPartNode);
    REQUIRE(AppliedLink(world, added.Value(), part));
    const usize rowsBefore = scene.save.Take(OuterId).crossReferences;
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    CHECK(scene.save.Take(OuterId).crossReferences == rowsBefore + 1);
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    const ObjectHandle component = AppliedComponentOf<SaveComponent>(
        scene.save.scene.env.allocator, world, scene.Node(other, scene.keeper));
    REQUIRE(!component.IsNull());
    auto sibling = world.With<SaveComponent>(
        component, [](SaveComponent& value) noexcept { return value.sibling.Handle(); });
    REQUIRE(sibling);
    CHECK(sibling.Value() == scene.NestedNode(other, NestedPartNode));
}

// 새 중첩 배치: I가 더한 중첩 G가 P'의 새 중첩 배치가 되고 I는 G를 흡수한다(다음 수집에
// NestedInstance가 없다). I2에도 G가 있다.
TEST(PrefabApply_SessionNestedAddedNested) {
    AppliedScene scene("prefab-apply-added-nested");
    REQUIRE(scene.Build(true));
    World& world = *scene.save.side.world;
    auto extra = LayerNodeOf(*scene.save.side.prefabs, scene.instance, scene.nodes.extra);
    REQUIRE(extra);
    REQUIRE(SetScore(world, extra.Value(), LayerScore));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    const PrefabAsset* asset = scene.save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->nested.Size() == 2);
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    auto otherExtra = LayerNodeOf(*scene.save.side.prefabs, other, scene.nodes.extra);
    REQUIRE(otherExtra);
    CHECK(ScoreOf(world, otherExtra.Value()) == LayerScore);
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(AppliedNestedCount(next.overrides) == 0);
}

// 추가 중첩 흡수(19-Pf7c2Apply): 같은 층 G를 같은 transform으로 가진 다른 인스턴스도 흡수해 다음
// 수집에 NestedInstance가 없다. transform이 다르면 흡수하지 않아 전파가 InvalidArgument로 실패하고
// Apply가 그 오류를 돌려준다(저장은 끝났다).
TEST(PrefabApply_NestedAbsorbNeedsSamePlacement) {
    AppliedScene scene("prefab-apply-absorb-placement");
    REQUIRE(scene.Build(true));
    Allocator& allocator = scene.save.scene.env.allocator;
    auto same = PlaceLayered(scene.save, SameLayerInstance, OuterId, At(0.0, 0.0, SecondY));
    PrefabOverrideSet moved(allocator);
    Transform shifted = LayerAt();
    shifted.translation.x += FirstX;
    AddNestedNode(moved, LayerNode, DuoId, shifted);
    auto other = scene.save.Place(MovedLayerInstance, OuterId, At(0.0, 0.0, -SecondY), &moved);
    PrefabOverrideSet swapped(allocator);
    AddNestedNode(swapped, LayerNode, PairId, LayerAt());
    auto foreign =
        scene.save.Place(OtherPrefabLayerInstance, OuterId, At(SecondY, 0.0, 0.0), &swapped);
    REQUIRE(same && other && foreign);
    PrefabApplyResult result(allocator);
    CHECK(ErrorOf(scene.Apply(result)) == ErrorCode::InvalidArgument);
    CHECK(result.saved);
    const PrefabAsset* asset = scene.save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->nested.Size() == 2);
    const PrefabRebaseResult* own = AppliedElement(result, scene.instance);
    const PrefabRebaseResult* absorbed = AppliedElement(result, same.Value());
    const PrefabRebaseResult* rejected = AppliedElement(result, other.Value());
    const PrefabRebaseResult* mismatched = AppliedElement(result, foreign.Value());
    REQUIRE(own != nullptr && absorbed != nullptr && rejected != nullptr && mismatched != nullptr);
    CHECK(own->rebased);
    CHECK(absorbed->rebased);
    CHECK(!absorbed->inPlace);
    CHECK(rejected->error == ErrorCode::InvalidArgument);
    CHECK(mismatched->error == ErrorCode::InvalidArgument);
    // 바꾸기 전 상태는 G를 담은 S와 옛 층 원형이다(undo가 층 인스턴스로 되살린다).
    CHECK(AppliedNestedCount(absorbed->before.placement.overrides) == 1);
    REQUIRE(absorbed->before.archetype.Get() != nullptr);
    CHECK(absorbed->before.archetype->LayeredNested().Size() == 1);
    PrefabPlacement next(allocator);
    REQUIRE(scene.Capture(absorbed->current, next));
    CHECK(AppliedNestedCount(next.overrides) == 0);
    REQUIRE(scene.Capture(own->current, next));
    CHECK(AppliedNestedCount(next.overrides) == 0);
}

// 흡수 인스턴스의 층 노드 아래 추가 Component는 전파 뒤에도 같은 NodeGuid로 P' 중첩 노드 아래에
// 있고, 흡수하지 않은 둘째 층 G2는 남는다(일부 흡수 — 다음 수집은 G2 NestedInstance 하나다).
TEST(PrefabApply_NestedAbsorbKeepsLayerNodes) {
    AppliedScene scene("prefab-apply-absorb-layer-nodes");
    REQUIRE(scene.Build(true));
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    PrefabOverrideSet layers(allocator);
    AddNestedNode(layers, LayerNode, DuoId, LayerAt());
    AddNestedNode(layers, KeptLayerNode, DuoId, At(-FirstX, SecondY, 0.0));
    auto placed = scene.save.Place(SameLayerInstance, OuterId, At(0.0, 0.0, SecondY), &layers);
    REQUIRE(placed);
    auto extra = LayerNodeOf(*scene.save.side.prefabs, placed.Value(), scene.nodes.extra);
    REQUIRE(extra);
    REQUIRE(world.AddComponent<SaveComponent>(extra.Value()));
    // 추가 Component의 NodeGuid다(부모가 층 [G] extra인 추가 Object).
    auto addedUnderLayer = [&](const PrefabOverrideSet& set) noexcept {
        for (usize index = 0; index < set.added.Size(); ++index) {
            const PrefabAddedNode& node = set.added[index];
            if (node.kind != PrefabAddedNodeKind::Object || node.parent == 0) {
                continue;
            }

            const PrefabNodeAddress& parent = set.addresses[node.parent - 1];
            if (parent.instancePath.Size() == 1 && parent.instancePath[0] == LayerNode &&
                parent.node == scene.nodes.extra) {
                return set.addresses[set.archetypeNodes + index].node;
            }
        }

        return Guid{};
    };
    PrefabPlacement before(allocator);
    REQUIRE(scene.Capture(placed.Value(), before));
    const Guid component = addedUnderLayer(before.overrides);
    REQUIRE(!(component == Guid{}));
    CHECK(AppliedNestedCount(before.overrides) == 2);

    PrefabApplyResult result(allocator);
    REQUIRE(scene.Apply(result));
    const PrefabRebaseResult* absorbed = AppliedElement(result, placed.Value());
    REQUIRE(absorbed != nullptr);
    CHECK(absorbed->rebased);
    PrefabPlacement next(allocator);
    REQUIRE(scene.Capture(absorbed->current, next));
    CHECK(addedUnderLayer(next.overrides) == component);
    REQUIRE(AppliedNestedCount(next.overrides) == 1);
    for (usize index = 0; index < next.overrides.added.Size(); ++index) {
        if (next.overrides.added[index].kind == PrefabAddedNodeKind::NestedInstance) {
            CHECK(next.overrides.addresses[next.overrides.archetypeNodes + index].node ==
                  KeptLayerNode);
        }
    }

    const PrefabInstanceRecord* record = scene.save.side.prefabs->FindInstance(absorbed->current);
    REQUIRE(record != nullptr);
    REQUIRE(record->archetype->LayeredNested().Size() == 1);
    CHECK(record->archetype->LayeredNested()[0].node == KeptLayerNode);
    // 층 [G] 노드는 이제 P' 중첩 노드다(같은 주소로 찾는다).
    CHECK(LayerNodeOf(*scene.save.side.prefabs, absorbed->current, scene.nodes.extra));
}

// 명시 표지: 올린 값·key의 표지가 지워지고, 고르지 않은 key 표지와 Instance 범위 표지는 남는다.
TEST(PrefabApply_ExplicitMarksCleared) {
    AppliedScene scene("prefab-apply-marks");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const ObjectHandle keeper = scene.Node(scene.instance, scene.keeper);
    REQUIRE(AppliedSetValue(world, keeper, EditedValue));
    REQUIRE(AppliedAddMarker(world, keeper, AppliedMarker));
    REQUIRE(AppliedAddMarker(world, keeper, KeptMarker));
    const ObjectHandle probe =
        AppliedComponentOf<CommandProbeComponent>(scene.save.scene.env.allocator, world, keeper);
    REQUIRE(world.With<CommandProbeComponent>(probe, [](CommandProbeComponent& value) noexcept {
        value.instanceOnly = InstanceOnlyValue;
    }));

    auto lease = scene.save.scene.env.types.Acquire(GeneratedType<PrefabOverrideActor>::Id());
    auto probeLease =
        scene.save.scene.env.types.Acquire(GeneratedType<CommandProbeComponent>::Id());
    REQUIRE(lease);
    REQUIRE(probeLease);
    const Guid valueField = FieldOf<PrefabOverrideActor>("value");
    const Guid markersField = FieldOf<PrefabOverrideActor>("markers");
    const Guid scopeField = FieldOf<CommandProbeComponent>("instanceOnly");
    const PathStep valuePath[] = {{valueField, 0, PathSelector::None}};
    const PathStep scopePath[] = {{scopeField, 0, PathSelector::None}};
    const Array<uint8> applied = AppliedKey(allocator, AppliedMarker);
    const Array<uint8> kept = AppliedKey(allocator, KeptMarker);
    REQUIRE(scene.marks.Add(PrefabNodeRef(scene.keeper), lease.Value(), valuePath));
    REQUIRE(scene.marks.AddKey(PrefabNodeRef(scene.keeper), lease.Value(), markersField,
                               PathKey{ValueKind::UInt32, applied.View()}));
    REQUIRE(scene.marks.AddKey(PrefabNodeRef(scene.keeper), lease.Value(), markersField,
                               PathKey{ValueKind::UInt32, kept.View()}));
    REQUIRE(scene.marks.Add(PrefabNodeRef(ProbeNode), probeLease.Value(), scopePath));

    REQUIRE(scene.Plan());
    const usize value = AppliedValueAt(scene.plan.set, scene.keeper, valueField);
    const usize key = AppliedKeyAt(scene.plan.set, applied.View());
    REQUIRE(value < scene.plan.set.values.Size());
    REQUIRE(key < scene.plan.set.keys.Size());
    const PrefabOverrideEntryRef picked[] = {{Kind::Value, static_cast<uint32>(value)},
                                             {Kind::Key, static_cast<uint32>(key)}};
    PrefabApplyResult result(allocator);
    REQUIRE(scene.Apply(result, picked));

    const Guid valueUnit[] = {valueField};
    const Guid scopeUnit[] = {scopeField};
    const OverrideSet* units = scene.marks.Units(PrefabNodeRef(scene.keeper));
    CHECK((units == nullptr || !units->Contains(Span<const Guid>(valueUnit))));
    const Span<const PrefabExplicitKey> keys = scene.marks.Keys(PrefabNodeRef(scene.keeper));
    REQUIRE(keys.Size() == 1);
    CHECK(keys[0].key.Size() == kept.Size());
    CHECK(memcmp(keys[0].key.Data(), kept.Data(), kept.Size()) == 0);
    const OverrideSet* scope = scene.marks.Units(PrefabNodeRef(ProbeNode));
    REQUIRE(scope != nullptr);
    CHECK(scope->Contains(Span<const Guid>(scopeUnit)));
}

// 모두 올린 뒤 I의 다음 수집은 Instance 범위 항목만 담는다.
TEST(PrefabApply_SourceInstanceCollectsEmpty) {
    AppliedScene scene("prefab-apply-collects-empty");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    const ObjectHandle keeper = scene.Node(scene.instance, scene.keeper);
    REQUIRE(AppliedSetValue(world, keeper, EditedValue));
    REQUIRE(AppliedAddMarker(world, keeper, AppliedMarker));
    REQUIRE(world.AddComponent<SaveComponent>(keeper));
    REQUIRE(world.With<CommandProbeComponent>(
        AppliedComponentOf<CommandProbeComponent>(scene.save.scene.env.allocator, world, keeper),
        [](CommandProbeComponent& value) noexcept { value.instanceOnly = InstanceOnlyValue; }));
    REQUIRE(world.DestroyActor(scene.Node(scene.instance, scene.doomed)));
    REQUIRE(world.Settle());
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    REQUIRE(next.overrides.values.Size() == 1);
    CHECK(next.overrides.values[0].path[0] == FieldOf<CommandProbeComponent>("instanceOnly"));
    CHECK(next.overrides.keys.IsEmpty());
    CHECK(next.overrides.added.IsEmpty());
    CHECK(next.overrides.removed.IsEmpty());
}

// 올릴 것 없음: Instance 범위 값만 있으면 성공이고 P byte가 그대로다.
TEST(PrefabApply_NothingToApply) {
    AppliedScene scene("prefab-apply-nothing");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(world.With<CommandProbeComponent>(
        AppliedComponentOf<CommandProbeComponent>(scene.save.scene.env.allocator, world,
                                                  scene.Node(scene.instance, scene.keeper)),
        [](CommandProbeComponent& value) noexcept { value.instanceOnly = InstanceOnlyValue; }));
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    CheckAppliedUnchanged(scene, before, result);
    CHECK(result.current == scene.instance);
}

// 열린 편집기: openAssets에 P가 있거나 원 World 세션이 P를 열었으면 Unsupported이고 P·I 그대로다.
TEST(PrefabApply_OpenSessionRejected) {
    AppliedScene scene("prefab-apply-open-session");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    REQUIRE(scene.Plan());
    const Snapshot before = scene.save.Take(OuterId);
    const AssetId open[] = {FixedId(OuterId)};
    PrefabApplyInput input = scene.Input();
    input.openAssets = open;
    PrefabApplyResult result(allocator);
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, input, result)) == ErrorCode::Unsupported);
    CheckAppliedUnchanged(scene, before, result);

    PrefabEditSession session(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.save.scene.set.Get();
    opening.placements = scene.save.side.placements.Get();
    opening.asset = FixedId(OuterId);
    opening.level = scene.save.side.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, session));
    PrefabEditSession* sessions[] = {&session};
    input = scene.Input();
    input.sessions = sessions;
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, input, result)) == ErrorCode::Unsupported);
    CheckAppliedUnchanged(scene, before, result);
}

// plan 불일치: plan 뒤 I 값을 바꾸면 InvalidArgument, I를 지우면 실패이고 P는 그대로다.
TEST(PrefabApply_PlanMismatchRejected) {
    AppliedScene scene("prefab-apply-plan-mismatch");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const ObjectHandle keeper = scene.Node(scene.instance, scene.keeper);
    REQUIRE(AppliedSetValue(world, keeper, EditedValue));
    REQUIRE(scene.Plan());
    REQUIRE(AppliedSetValue(world, keeper, SecondValue));
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(allocator);
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, scene.Input(), result)) ==
          ErrorCode::InvalidArgument);
    CheckAppliedUnchanged(scene, before, result);

    REQUIRE(scene.Plan());
    REQUIRE(AppliedDestroy(world, *scene.save.side.prefabs, scene.instance));
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, scene.Input(), result)) != ErrorCode::None);
    CHECK(scene.save.Take(OuterId) == before);
    CHECK(!result.written);
}

// 입력 검사: 분기마다 InvalidArgument이고 P·I 그대로다.
TEST(PrefabApply_InputRejected) {
    AppliedScene scene("prefab-apply-input");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    REQUIRE(scene.Plan());
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(allocator);
    auto rejected = [&](const PrefabApplyInput& input, const char* label) noexcept {
        const ErrorCode error = ErrorOf(ApplyPrefabInstance(allocator, input, result));
        CHECK(error == ErrorCode::InvalidArgument);
        CheckAppliedUnchanged(scene, before, result);
        (void)label;
    };

    PrefabApplyInput input = scene.Input();
    input.plan = nullptr;
    rejected(input, "null plan");
    input = scene.Input();
    input.scratch = scene.save.side.placements.Get();
    rejected(input, "scratch is source");
    input = scene.Input();
    input.sync = scene.scratch.sync.Get();
    rejected(input, "sync of another world");
    PrefabEditSession* nullSessions[] = {nullptr};
    input = scene.Input();
    input.sessions = nullSessions;
    rejected(input, "null session");
    PrefabExplicitOverrides otherMarks(allocator);
    input = scene.Input();
    input.explicitOverrides = &otherMarks;
    rejected(input, "marks differ");
    input = scene.Input();
    input.sync = nullptr;
    rejected(input, "instance not rebased");
    EditorSide tryout(scene.save.scene);
    REQUIRE(tryout.Start(TryoutSalt, false, WorldKind::Tryout));
    input = scene.Input();
    input.scratch = tryout.placements.Get();
    rejected(input, "scratch not an editor world");
}

// 열기 실패: 적용 World에 P 편집 세션이 이미 있으면 열기가 AlreadyExists이고 P·I 그대로다.
TEST(PrefabApply_FailureLeavesAssetAndInstance) {
    AppliedScene scene("prefab-apply-open-failure");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    PrefabEditSession occupied(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.save.scene.set.Get();
    opening.placements = scene.scratch.placements.Get();
    opening.asset = FixedId(OuterId);
    opening.level = scene.scratch.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, occupied));
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(allocator);
    CHECK(ErrorOf(scene.Apply(result)) == ErrorCode::AlreadyExists);
    CheckAppliedUnchanged(scene, before, result);
    CHECK(AppliedValueOf(world, scene.Node(scene.instance, scene.keeper)) == EditedValue);
}

// 저장 뒤 전파 실패: 원 World 세션 인스턴스의 fill이 실패하면 저장은 남고(saved) 그 원소 오류를
// 돌려준다. I는 전파된다.
TEST(PrefabApply_SaveThenRebaseFailureReported) {
    AppliedScene scene("prefab-apply-rebase-failure");
    REQUIRE(scene.Build());
    REQUIRE(scene.AuthorHolder());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    PrefabEditSession holder(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.save.scene.set.Get();
    opening.placements = scene.save.side.placements.Get();
    opening.asset = FixedId(HolderId);
    opening.level = scene.save.side.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, holder));
    REQUIRE(holder.Nested().Size() == 1);
    const PrefabInstanceId held = holder.Nested()[0];
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    REQUIRE(scene.Plan());
    PrefabEditSession* sessions[] = {&holder};
    PrefabApplyInput input = scene.Input();
    input.sessions = sessions;
    input.sessionInputs.fill = &AppliedFailingSessionFill;
    PrefabApplyResult result(allocator);
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, input, result)) == ErrorCode::Unsupported);
    CHECK(result.saved);
    CHECK(result.written);
    const PrefabRebaseResult* failed = AppliedElement(result, held);
    REQUIRE(failed != nullptr);
    CHECK(failed->error == ErrorCode::Unsupported);
    const PrefabRebaseResult* own = AppliedElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->rebased);
    CHECK(AppliedValueOf(world, scene.Node(AppliedCurrent(result, scene.second), scene.keeper)) ==
          EditedValue);
}

// 순환: P를 품은 Q를 G로 더해 올리면 저장이 PrefabCycle로 거부하고 P·I가 그대로다.
TEST(PrefabApply_NestedCycleRejected) {
    AppliedScene scene("prefab-apply-cycle");
    REQUIRE(scene.save.ready && AuthorPairAndDuo(scene.save, scene.nodes) && scene.AuthorOuter());
    REQUIRE(scene.AuthorHolder());
    PrefabOverrideSet set(scene.save.scene.env.allocator);
    AddNestedNode(set, LayerNode, HolderId, LayerAt());
    auto placed = scene.save.Place(SecondInstance, OuterId, At(0.0, SecondY, 0.0), &set);
    REQUIRE(placed);
    scene.instance = placed.Value();
    REQUIRE(scene.StartScratch());
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    AssetDiagnostic failure;
    CHECK(ErrorOf(scene.Apply(result, {}, false, &failure)) == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabCycle);
    CheckAppliedUnchanged(scene, before, result);
    // 적용 World는 비었다(같은 적용 World로 다시 열 수 있다).
    PrefabEditSession again(scene.save.scene.env.allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.save.scene.set.Get();
    opening.placements = scene.scratch.placements.Get();
    opening.asset = FixedId(OuterId);
    opening.level = scene.scratch.level;
    CHECK(OpenPrefabAssetForEditing(opening, again));
}

// 같은 적용 World로 Apply를 두 번 한다.
TEST(PrefabApply_ScratchReusable) {
    AppliedScene scene("prefab-apply-scratch-reuse");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    PrefabApplyResult first(allocator);
    REQUIRE(scene.Apply(first));
    scene.instance = first.current;
    scene.second = AppliedCurrent(first, scene.second);
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), SecondValue));
    PrefabApplyResult again(allocator);
    REQUIRE(scene.Apply(again));
    CHECK(AppliedValueOf(world, scene.Node(AppliedCurrent(again, scene.second), scene.keeper)) ==
          SecondValue);
}

// 세션 인스턴스: sync 없이 원 World 세션 Q의 중첩 Outer 인스턴스에서 올린다.
TEST(PrefabApply_SessionInstance) {
    AppliedScene scene("prefab-apply-session-instance");
    REQUIRE(scene.Build());
    REQUIRE(scene.AuthorHolder());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    PrefabEditSession holder(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.save.scene.set.Get();
    opening.placements = scene.save.side.placements.Get();
    opening.asset = FixedId(HolderId);
    opening.level = scene.save.side.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, holder));
    REQUIRE(holder.Nested().Size() == 1);
    scene.instance = holder.Nested()[0];
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    scene.prepare = PrefabApplyPlanInput{};
    scene.prepare.capture.guids = holder.Guids();
    REQUIRE(PlanPrefabApply(*scene.save.side.prefabs, scene.instance, scene.prepare, scene.plan));
    PrefabEditSession* sessions[] = {&holder};
    PrefabApplyInput input = scene.Input();
    input.sync = nullptr;
    input.sessions = sessions;
    input.explicitOverrides = nullptr;
    PrefabApplyResult result(allocator);
    REQUIRE(ApplyPrefabInstance(allocator, input, result));
    CHECK(result.saved);
    REQUIRE(holder.Nested().Size() == 1);
    CHECK(holder.Nested()[0] == result.current);
    CHECK(AppliedValueOf(world, scene.Node(result.current, scene.keeper)) == EditedValue);
    PrefabPlacement next(allocator);
    PrefabPlacementCaptureInput capture;
    capture.guids = holder.Guids();
    REQUIRE(CapturePrefabPlacement(*scene.save.side.prefabs, result.current, capture, next));
    CHECK(next.overrides.values.IsEmpty());
}

// undo 재료: previousRevision이 옛 contentRevision이고, before 선택이면 I 원소 before가 차며,
// current가 그 원소의 current다.
TEST(PrefabApply_UndoMaterial) {
    AppliedScene scene("prefab-apply-undo");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    const ContentHash old = scene.Revision();
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    REQUIRE(result.saves.Size() == 1);
    CHECK(result.saves[0].asset == FixedId(OuterId));
    CHECK(result.saves[0].previousRevision == old);
    CHECK(result.saves[0].saved && result.saves[0].written);
    CHECK(scene.Revision() != old);
    const PrefabRebaseResult* own = AppliedElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->current == result.current);
    CHECK(own->before.archetype.Get() != nullptr);
    CHECK(own->before.archetype.Get() != nullptr &&
          own->before.archetype->ResolvedRevision() == scene.plan.resolvedRevision);
}

// 중첩 층으로 간 추가 Component(19-Pf7c2Apply PF7c2c2): 레벨 Actor의 SoftEntityId(소유 Actor
// Entity·이름)가 가리키면 전파 뒤에도 다시 spawn한 그 Component로 풀린다. 전파 진단은 흡수이고
// 주소 바뀜은 없다(비Actor). 그 노드의 옛 명시 표지가 지워진다.
TEST(PrefabApply_NestedAddedKeepsSoftReference) {
    AppliedScene scene("prefab-apply-nested-added");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const ObjectHandle level = scene.save.side.level;
    auto added =
        world.AddComponent<SaveComponent>(scene.NestedNode(scene.instance, scene.nodes.holder));
    REQUIRE(added);
    auto node = scene.save.side.sync->NodeGuid(added.Value());
    REQUIRE(node);
    auto lease = scene.save.scene.env.types.Acquire(GeneratedType<SaveComponent>::Id());
    REQUIRE(lease);
    const PathStep valuesPath[] = {{FieldOf<SaveComponent>("values"), 0, PathSelector::None}};
    REQUIRE(scene.marks.Add(PrefabNodeRef(node.Value()), lease.Value(), valuesPath));
    const ObjectHandle referrer = scene.save.Spawn<SaveActor>();
    REQUIRE(!referrer.IsNull());
    auto ref = world.MakeEntityRef(allocator, added.Value(), level);
    REQUIRE(ref);
    CHECK(!ref.Value().subPath.IsEmpty());
    REQUIRE(world.With<SaveActor>(
        referrer, [&](SaveActor& value) noexcept { CHECK(value.target.Assign(ref.Value())); }));
    CHECK(world.Resolve(ref.Value(), level) == added.Value());

    PrefabApplyResult result(allocator);
    REQUIRE(scene.Apply(result));
    const PrefabAsset* asset = scene.save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->nested.Size() == 1);
    CHECK(AppliedAddedAt(asset->nested[0].overrides, node.Value()) <
          asset->nested[0].overrides.added.Size());
    const PrefabRebaseResult* own = AppliedElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->rebased);
    CHECK(AppliedHasIssue(own->issues.View(), AssetDiagnosticCode::PrefabAddedNodeAbsorbed));
    CHECK(!AppliedHasIssue(own->issues.View(), AssetDiagnosticCode::PrefabAddedNodeAddressChanged));
    CHECK(scene.marks.Units(PrefabNodeRef(node.Value())) == nullptr);

    // 저장한 참조 값은 그대로이고, 다시 spawn한 Component(원형 노드 ([N], X))로 풀린다.
    const Guid path[] = {FirstInstance};
    auto moved = FindPrefabNode(*scene.save.side.prefabs, own->current, Span<const Guid>(path),
                                node.Value());
    REQUIRE(moved);
    EntityRef held(allocator);
    REQUIRE(world.With<SaveActor>(referrer, [&](SaveActor& value) noexcept {
        held.entity = value.target.entity;
        CHECK(held.subPath.TryAssign(value.target.subPath.View()));
    }));
    CHECK(held.entity == ref.Value().entity);
    CHECK(world.Resolve(held, level) == moved.Value());
}

// 고르기 오류: 고른 추가 Component가 External 추가 Actor를 끌어오면 그 오류이고 P·I 그대로다.
TEST(PrefabApply_SelectionErrorKeepsState) {
    AppliedScene scene("prefab-apply-selection-error");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    const ObjectHandle outsider = scene.save.Spawn<SaveActor>();
    const ObjectHandle root = scene.save.Spawn<SaveActor>();
    REQUIRE(world.With<SaveActor>(
        root, [&](SaveActor& value) noexcept { value.target.entity = EntityOf(world, outsider); }));
    auto child = world.AddComponent<SaveComponent>(root);
    REQUIRE(child);
    scene.fill.roots[0] = root;
    scene.fill.rootCount = 1;
    auto node = scene.save.side.sync->NodeGuid(child.Value());
    REQUIRE(node);
    REQUIRE(scene.Plan());
    const usize entry = AppliedAddedAt(scene.plan.set, node.Value());
    REQUIRE(entry < scene.plan.set.added.Size());
    const PrefabOverrideEntryRef picked[] = {{Kind::Added, static_cast<uint32>(entry)}};
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    CHECK(ErrorOf(ApplyPrefabInstance(scene.save.scene.env.allocator, scene.Input(picked),
                                      result)) == ErrorCode::InvalidArgument);
    CheckAppliedUnchanged(scene, before, result);
    CHECK(AppliedHasIssue(result.issues.View(), AssetDiagnosticCode::PrefabApplySkipped));
}

// 디스크 저장만 실패: 메모리 P는 바뀌어(written) I2가 새 원형으로 전파되고 저장 오류를 돌려준다.
TEST(PrefabApply_DiskFailureStillRebases) {
    AppliedScene scene("prefab-apply-disk-failure");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    auto& files = scene.save.scene.project.files;
    REQUIRE(scene.Plan());
    files.faults.failWriteCall = files.WriteCalls() + 1;
    PrefabApplyResult result(scene.save.scene.env.allocator);
    const ErrorCode error =
        ErrorOf(ApplyPrefabInstance(scene.save.scene.env.allocator, scene.Input(), result));
    files.faults.failWriteCall = 0;
    CHECK(error != ErrorCode::None);
    CHECK(!result.saved);
    CHECK(result.written);
    const PrefabRebaseResult* own = AppliedElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->rebased);
    CHECK(AppliedValueOf(world, scene.Node(AppliedCurrent(result, scene.second), scene.keeper)) ==
          EditedValue);
}

namespace {

// variant V(Pair 기준 — holder score)와 그 인스턴스 I·I2다.
bool AppliedBuildVariant(AppliedScene& scene) noexcept {
    SaveScene& save = scene.save;
    if (!save.ready || !AuthorPairAndDuo(save, scene.nodes) ||
        !save.NewPrefab(VariantId, VariantPath)) {
        return false;
    }

    World& world = *save.side.world;
    auto edit = save.Place(PrefabVariantEditGuid(FixedId(VariantId)), PairId, Transform{});
    if (!edit) {
        return false;
    }

    auto holder = FindPrefabNode(*save.side.prefabs, edit.Value(), scene.nodes.holder);
    if (!holder || !SetScore(world, holder.Value(), VariantScore) ||
        !save.Save(VariantInput(save, edit.Value()), VariantId) ||
        !AppliedDestroy(world, *save.side.prefabs, edit.Value()) ||
        !scene.ResetSync(save.scene.env.allocator)) {
        return false;
    }

    auto placed = save.Place(SecondInstance, VariantId, At(0.0, SecondY, 0.0));
    auto other = save.Place(ThirdInstance, VariantId, At(0.0, -SecondY, 0.0));
    if (!placed || !other) {
        return false;
    }

    scene.instance = placed.Value();
    scene.second = other.Value();
    return scene.StartScratch();
}

} // namespace

// variant: V 인스턴스의 target score가 V overrides에 병합되어 I2에 보이고 V의 holder score가
// 남는다.
TEST(PrefabApply_VariantMerges) {
    AppliedScene scene("prefab-apply-variant");
    REQUIRE(AppliedBuildVariant(scene));
    World& world = *scene.save.side.world;
    REQUIRE(SetScore(world, scene.Node(scene.instance, scene.nodes.target), BodyScore));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, {}, true));
    CHECK(result.saved);
    const PrefabAsset* asset = scene.save.Asset(VariantId);
    REQUIRE(asset != nullptr);
    CHECK(asset->overrides.values.Size() == 2);
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(ScoreOf(world, scene.Node(other, scene.nodes.target)) == BodyScore);
    CHECK(ScoreOf(world, scene.Node(other, scene.nodes.holder)) == VariantScore);
}

// variant: 올릴 것 없음은 성공·P 그대로이고, plan 뒤 I가 바뀌면 거부한다.
TEST(PrefabApply_VariantNothingOrChanged) {
    AppliedScene scene("prefab-apply-variant-nothing");
    REQUIRE(AppliedBuildVariant(scene));
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const Snapshot before = scene.save.Take(VariantId);
    PrefabApplyResult result(allocator);
    REQUIRE(scene.Apply(result, {}, true));
    CHECK(scene.save.Take(VariantId) == before);
    CHECK(!result.written);

    REQUIRE(SetScore(world, scene.Node(scene.instance, scene.nodes.target), BodyScore));
    REQUIRE(scene.Plan(true));
    REQUIRE(SetScore(world, scene.Node(scene.instance, scene.nodes.target), NestedScore));
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, scene.Input(), result)) ==
          ErrorCode::InvalidArgument);
    CHECK(scene.save.Take(VariantId) == before);
    CHECK(!result.written);
}

// 두 단계 중첩 부모의 추가 노드(16.30.6절 M1): Holder 인스턴스의 [HolderNested, FirstInstance]
// holder에 더한 Component를 올리면 Q' 원형 노드가 되고 그 인스턴스가 흡수한다(holder Component 수
// 그대로 — X 하나, 다음 수집에 추가 항목 없음).
TEST(PrefabApply_AddedUnderDeepNestedAbsorbed) {
    AppliedScene scene("prefab-apply-added-under-deep-nested");
    REQUIRE(scene.Build());
    REQUIRE(scene.AuthorHolder());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    scene.fill.instanceGuid = DeepHolderInstance;
    auto placed = scene.save.Place(DeepHolderInstance, HolderId, At(0.0, 0.0, DeepHolderZ));
    REQUIRE(placed);
    scene.instance = placed.Value();
    const Guid path[] = {HolderNested, FirstInstance};
    auto holder = FindPrefabNode(*scene.save.side.prefabs, scene.instance, Span<const Guid>(path),
                                 scene.nodes.holder);
    REQUIRE(holder);
    auto added = world.AddComponent<SaveComponent>(holder.Value());
    REQUIRE(added);
    auto node = scene.save.side.sync->NodeGuid(added.Value());
    REQUIRE(node);
    const auto count = [&](ObjectHandle actor) noexcept {
        Array<ObjectHandle> all(allocator);
        auto read = world.With<Actor>(
            actor, [&](Actor& owner) noexcept { return all.TryAppend(owner.Components()).IsOk(); });
        CHECK(read && read.Value());
        return all.Size();
    };
    const usize components = count(holder.Value());
    PrefabApplyResult result(allocator);
    REQUIRE(scene.Apply(result));
    auto resolved = scene.save.Archetype(HolderId);
    REQUIRE(resolved);
    // Q'에서 X는 중첩 Outer 배치의 추가 노드라 [HolderNested] 묶음 주 경로에 펼쳐진다.
    const Guid outerPath[] = {HolderNested};
    CHECK(resolved.Value().archetype->FindNode(Span<const Guid>(outerPath), node.Value()));
    auto moved = FindPrefabNode(*scene.save.side.prefabs, result.current, Span<const Guid>(path),
                                scene.nodes.holder);
    REQUIRE(moved);
    CHECK(count(moved.Value()) == components);
    PrefabPlacement next(allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.added.IsEmpty());
}

} // namespace rocks::prefab_placement_test::apply_finish_file
