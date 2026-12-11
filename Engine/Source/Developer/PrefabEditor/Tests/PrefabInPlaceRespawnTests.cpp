#include <PrefabEditor/PrefabPlacementSync.h>
#include <TestSupport/Test.h>
#include "PrefabInPlaceTestScene.h"
#include "PrefabOverrideTestScene.h"

// 제자리 갱신이 다시 spawn으로 가는 경우·묶음·세션·뒤 확인 시험이다(Docs/Design/Prefab/
// 16-Pf7bInPlace.ko.md 16.24.8절 PF7b): 모양·구조 필드·Event·body 진단·뗀 root는 다시 spawn이고,
// 층·세션 인스턴스는 제자리이며, 한 Level에 제자리와 다시 spawn이 섞이면 한 번 훑는다. 제자리 뒤
// 되돌리기·저장 기록·수집 집합이 다시 spawn과 맞는다.
namespace rocks::prefab_placement_test::in_place_respawn_file {

using namespace in_place_test;
using reflection_text::AssignmentKind;
using reflection_text::TextAssignment;
using world_fixture::PrefabLinkActor;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectLogicComponent;

namespace {

// 본문 → 중첩 교차 참조 prefab이다.
constexpr uint64 CrossId = 5772;
constexpr const char* CrossPath = "/Game/Prefabs/Cross";
// 수집 비교 시험의 인스턴스 Map key·값과 원형이 더하는 key다.
constexpr const char* InstanceScoreKey = "scores[3]";
constexpr const char* InstanceScoreText = "30";
constexpr const char* RevisedScoreKey = "scores[1]";
constexpr const char* RevisedScoreText = "10";
// 다시 spawn 까닭 Debug 로그의 구별 조각이다(PrefabInPlaceUpdate.cpp의 까닭 문구).
constexpr const char* ShapeReason = "the node table or the path rows changed";
constexpr const char* StructureReason = "a changed unit is a structure field";
constexpr const char* EventReason = "an event binding changed in the archetype";
constexpr const char* TopRootReason = "unanchored transform of a top-level root";
constexpr const char* BodyIssueReason = "state the capture only diagnoses";

// 다시 spawn을 단언한다(결과·옛 항목 없음).
void CheckRespawn(PrefabWorld& prefabs, const PrefabRebaseResult& result,
                  PrefabInstanceId id) noexcept {
    CHECK(result.error == ErrorCode::None);
    CHECK(result.rebased);
    CHECK(!result.inPlace);
    CHECK(result.current.IsValid());
    CHECK(result.current != id);
    CHECK(prefabs.FindInstance(id) == nullptr);
}

void CheckInPlace(const PrefabRebaseResult& result, PrefabInstanceId id) noexcept {
    CHECK(result.error == ErrorCode::None);
    CHECK(result.rebased);
    CHECK(result.inPlace);
    CHECK(result.current == id);
}

Result<void> RebaseOne(SaveScene& save, PrefabInstanceId id, PrefabRebaseResult& out,
                       const PrefabRebaseOptions& options = {}) noexcept {
    return RebasePrefabInstance(*save.side.sync, {}, id, options, out);
}

// component의 fired를 자기 Add에 잇는다(Event 바인딩).
bool BindFired(InPlaceScene& scene, ObjectHandle component) noexcept {
    auto add = scene.save.scene.env.types.FindFunctionByName(
        GeneratedType<PrefabEventComponent>::Id(), "Add");
    if (!add) {
        return false;
    }

    const Guid function = add.Value().Schema().id;
    World& world = scene.Edit();
    auto bound =
        world.With<PrefabEventComponent>(component, [&](PrefabEventComponent& value) noexcept {
            return value.fired.TryBind(world.Objects(), world.Access(), component, function).IsOk();
        });
    return bound && bound.Value();
}

ObjectHandle PartOf(World& world, ObjectHandle owner) noexcept {
    auto part = world.With<SubobjectActor>(
        owner, [](SubobjectActor& actor) noexcept { return actor.Part(); });
    CHECK(part);
    return part ? part.Value() : ObjectHandle{};
}

// 인스턴스 owner root를 밖 Actor root에 붙였다 떼어 앵커 없는 root로 만든다.
bool DetachRoot(InPlaceScene& scene, ObjectHandle root) noexcept {
    const ObjectHandle outside = scene.save.Spawn<SubobjectActor>();
    if (outside.IsNull()) {
        return false;
    }

    const ObjectHandle outsideRoot = RootOf(scene.Edit(), outside);
    auto attached = scene.Edit().With<SceneComponent>(
        root, [&](SceneComponent& value) noexcept { return value.AttachTo(outsideRoot); });
    auto detached = scene.Edit().With<SceneComponent>(
        root, [](SceneComponent& value) noexcept { return value.Detach(); });
    return attached && detached &&
           scene.Edit().GetComponentAnchor(root).Error() == ErrorCode::NotFound;
}

// 원형 owner root relative를 바꾼다.
bool MoveArchetypeRoot(InPlaceScene& scene) noexcept {
    return SetRelativeLocation(scene.Edit(), RootOf(scene.Edit(), scene.owner),
                               Vec3d(PartX, 0.0, RootHeight));
}

// 본문 Actor 하나의 strong이 target을 가리키게 한다.
ObjectHandle LinkTo(InPlaceScene& scene, ObjectHandle target) noexcept {
    const ObjectHandle link = scene.save.Spawn<PrefabLinkActor>();
    const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
    if (link.IsNull() || !WriteReference(scene.Alloc(), scene.Edit(), link, strongPath, target,
                                         ValueKind::ObjectReference)) {
        return ObjectHandle{};
    }

    return link;
}

} // namespace

// 원형에 노드를 더하면 다시 spawn이다(새 노드가 있다).
TEST(PrefabInPlace_NodeAddedRespawns) {
    InPlaceScene scene("prefab-in-place-node-added");
    REQUIRE(scene.ready);
    LogCount reason(ShapeReason);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle extra = scene.save.Spawn<SaveActor>();
    REQUIRE(!extra.IsNull());
    const ObjectHandle roots[] = {scene.main, scene.side, scene.owner, extra};
    REQUIRE(scene.Resave(roots));

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckRespawn(scene.Prefabs(), result, placed.Value());
    CHECK(reason.Count() == 1);
    CHECK(!scene.Node(result.current, EntityOf(scene.Edit(), extra)).IsNull());
}

// 같은 NodeGuid 노드의 타입이 바뀌면 다시 spawn이다.
TEST(PrefabInPlace_NodeTypeChangedRespawns) {
    InPlaceScene scene("prefab-in-place-node-type");
    REQUIRE(scene.ready);
    LogCount reason(ShapeReason);
    REQUIRE(scene.AddMainComponent<PrefabEventComponent>());
    REQUIRE(scene.Resave());
    auto placed = scene.Place();
    REQUIRE(placed);
    REQUIRE(!scene.Node(placed.Value(), ComponentNode).IsNull());
    REQUIRE(scene.AddMainComponent<SubobjectLogicComponent>());
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckRespawn(scene.Prefabs(), result, placed.Value());
    CHECK(reason.Count() == 1);
    const ObjectHandle component = scene.Node(result.current, ComponentNode);
    CHECK(scene.Edit()
              .With<SubobjectLogicComponent>(component,
                                             [](SubobjectLogicComponent&) noexcept { return true; })
              .IsOk());
}

// 중첩 배치 transform이 바뀌면 다시 spawn이다(경로 frame이 바뀐다).
TEST(PrefabInPlace_NestedTransformRespawns) {
    SaveScene save("prefab-in-place-nested-transform");
    REQUIRE(save.ready);
    LogCount reason(ShapeReason);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    auto nested = save.Place(NestedPairNode, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const PrefabInstanceId ids[] = {nested.Value()};
    REQUIRE(save.Save(save.Input(ids), OuterId));
    auto placed = save.Place(FirstInstance, OuterId, Transform{});
    REQUIRE(placed);
    REQUIRE(
        SetPrefabInstanceTransform(*save.side.prefabs, nested.Value(), At(FirstX, SecondY, 0.0)));
    REQUIRE(save.Save(save.Input(ids), OuterId));

    PrefabRebaseResult result(save.scene.env.allocator);
    REQUIRE(RebaseOne(save, placed.Value(), result));
    CheckRespawn(*save.side.prefabs, result, placed.Value());
    CHECK(reason.Count() == 1);
}

// 원형 부착(선언 subobject part의 attachParent — 제자리로 쓸 수 없는 구조 필드)이 바뀌면 다시
// spawn이다.
TEST(PrefabInPlace_AttachParentRespawns) {
    InPlaceScene scene("prefab-in-place-attach-parent");
    REQUIRE(scene.ready);
    LogCount reason(StructureReason);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle part = PartOf(scene.Edit(), scene.owner);
    const ObjectHandle root = RootOf(scene.Edit(), scene.owner);
    REQUIRE(!part.IsNull() && !root.IsNull());
    auto parent = scene.Edit().With<SceneComponent>(
        part, [](SceneComponent& value) noexcept { return value.Parent(); });
    REQUIRE(parent);
    REQUIRE(scene.Edit().With<SceneComponent>(part, [&](SceneComponent& value) noexcept {
        return parent.Value().IsNull() ? value.AttachTo(root) : value.Detach();
    }));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckRespawn(scene.Prefabs(), result, placed.Value());
    CHECK(reason.Count() == 1);
}

// 원형 Event 연결이 바뀌면 다시 spawn이다.
TEST(PrefabInPlace_EventBindingRespawns) {
    InPlaceScene scene("prefab-in-place-event");
    REQUIRE(scene.ready);
    LogCount reason(EventReason);
    REQUIRE(scene.AddMainComponent<PrefabEventComponent>());
    REQUIRE(scene.Resave());
    auto placed = scene.Place();
    REQUIRE(placed);
    REQUIRE(BindFired(scene, scene.component));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckRespawn(scene.Prefabs(), result, placed.Value());
    CHECK(reason.Count() == 1);
}

// 값만 바뀌어도 respawnOnly면 다시 spawn이다.
TEST(PrefabInPlace_RespawnOnlyOption) {
    InPlaceScene scene("prefab-in-place-respawn-only");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseStats stats;
    PrefabRebaseOptions options = RespawnOnlyOptions();
    options.stats = &stats;
    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result, options));
    CheckRespawn(scene.Prefabs(), result, placed.Value());
    CHECK(ValueOf(scene.Edit(), scene.Node(result.current, scene.mainNode)) == RevisedValue);
    CHECK(stats.inPlace == 0);
    CHECK(stats.rebased == 1);
}

// 앵커 없이 뗀 root가 있는 인스턴스는 원형 relativeTransform이 바뀌면 다시 spawn이다(부모 기준
// 값을 쓰지 않는다).
TEST(PrefabInPlace_DetachedRootRespawns) {
    InPlaceScene scene("prefab-in-place-detached-root");
    REQUIRE(scene.ready);
    LogCount reason(TopRootReason);
    auto placed = scene.Place();
    REQUIRE(placed);
    REQUIRE(DetachRoot(scene, RootOf(scene.Edit(), scene.Node(placed.Value(), scene.ownerNode))));
    REQUIRE(MoveArchetypeRoot(scene));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckRespawn(scene.Prefabs(), result, placed.Value());
    CHECK(reason.Count() == 1);
}

// 인스턴스가 Event를 연결했으면(수집 body 진단) 원형이 값만 바꿔도 다시 spawn이다.
TEST(PrefabInPlace_BodyIssueRespawns) {
    InPlaceScene scene("prefab-in-place-body-issue");
    REQUIRE(scene.ready);
    LogCount reason(BodyIssueReason);
    REQUIRE(scene.AddMainComponent<PrefabEventComponent>());
    REQUIRE(scene.Resave());
    auto placed = scene.Place();
    REQUIRE(placed);
    REQUIRE(BindFired(scene, scene.Node(placed.Value(), ComponentNode)));
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckRespawn(scene.Prefabs(), result, placed.Value());
    CHECK(reason.Count() == 1);
    CHECK(ValueOf(scene.Edit(), scene.Node(result.current, scene.mainNode)) == RevisedValue);
}

// 층 원형 레벨 인스턴스(Duo를 추가 중첩으로)는 층 prefab 값만 바뀌면 제자리다.
TEST(PrefabInPlace_LayeredInstance) {
    SaveScene save("prefab-in-place-layered");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    PrefabWorld& prefabs = *save.side.prefabs;
    World& world = *save.side.world;
    auto placed = PlaceLayered(save, FirstInstance, PairId);
    REQUIRE(placed);
    auto extra = LayerNodeOf(prefabs, placed.Value(), authors.nodes.extra);
    REQUIRE(extra);
    REQUIRE(SetScore(world, authors.extra, RevisedLayerScore));
    REQUIRE(ResaveDuo(save, authors));

    PrefabRebaseResult result(save.scene.env.allocator);
    REQUIRE(RebaseOne(save, placed.Value(), result));
    CheckInPlace(result, placed.Value());
    auto after = LayerNodeOf(prefabs, placed.Value(), authors.nodes.extra);
    REQUIRE(after);
    CHECK(after.Value() == extra.Value());
    CHECK(ScoreOf(world, after.Value()) == RevisedLayerScore);
}

// 층 prefab 값 변경과 인스턴스 override가 같은 단위에 겹치면 override가 남는다.
TEST(PrefabInPlace_LayeredOverlap) {
    SaveScene save("prefab-in-place-layered-overlap");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    PrefabWorld& prefabs = *save.side.prefabs;
    World& world = *save.side.world;
    auto placed = PlaceLayered(save, FirstInstance, PairId);
    REQUIRE(placed);
    auto extra = LayerNodeOf(prefabs, placed.Value(), authors.nodes.extra);
    REQUIRE(extra);
    REQUIRE(SetScore(world, extra.Value(), InstanceScore));
    REQUIRE(SetScore(world, authors.extra, RevisedLayerScore));
    REQUIRE(ResaveDuo(save, authors));

    PrefabRebaseResult result(save.scene.env.allocator);
    REQUIRE(RebaseOne(save, placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(ScoreOf(world, extra.Value()) == InstanceScore);
}

// 세션 인스턴스(Outer 세션 중첩·variant 편집 인스턴스)와 같은 Level 레벨 인스턴스는 값만 바뀌면
// 모두 제자리다: 세션 자리·id가 그대로이고 훑기가 없다.
TEST(PrefabInPlace_SessionInstance) {
    SaveScene save("prefab-in-place-sessions");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    REQUIRE(SaveOuter(save));
    REQUIRE(SaveVariant(save, PairId));

    OpenWorld open(save);
    REQUIRE(open.ready);
    Allocator& allocator = save.scene.env.allocator;
    PrefabWorld& opened = *open.side.prefabs;
    PrefabEditSession outer(allocator);
    PrefabEditSession variant(allocator);
    REQUIRE(open.Open(outer));
    REQUIRE(open.Open(variant, VariantId));
    REQUIRE(outer.Nested().Size() == 1);
    const PrefabInstanceId nested = outer.Nested()[0];
    const PrefabInstanceId edit = variant.Variant();
    auto placed = PlaceIn(*open.side.placements, open.side.level, allocator, ThirdInstance, PairId);
    REQUIRE(placed);
    const ObjectHandle editTarget = NodeOf(opened, edit, authors.nodes.target);

    REQUIRE(SetScore(*save.side.world, authors.target, RevisedScore));
    REQUIRE(ResavePair(save, authors));
    PrefabEditSession* const sessions[] = {&outer, &variant};
    Array<PrefabRebaseResult> results(allocator);
    PrefabRebaseStats stats;
    PrefabRebaseOptions options;
    options.stats = &stats;
    REQUIRE(RebaseWorld(open.side, sessions, results, options));
    REQUIRE(results.Size() == 3);
    for (const PrefabRebaseResult& result : results) {
        CheckInPlace(result, result.old);
        CHECK(ScoreOf(*open.side.world, NodeOf(opened, result.current, authors.nodes.target)) ==
              RevisedScore);
    }

    CHECK(outer.Nested()[0] == nested);
    CHECK(variant.Variant() == edit);
    CHECK(NodeOf(opened, edit, authors.nodes.target) == editTarget);
    CHECK(stats.inPlace == 3);
    CHECK(stats.rebased == 3);
    CHECK(stats.bodyWalks == 0);
}

// 한 Level에 제자리 둘과 다시 spawn 하나(뗀 root)가 섞이면 훑기는 한 번이고 본문 참조가 셋 모두의
// 지금 노드를 가리킨다.
TEST(PrefabInPlace_MixedLevelGroup) {
    InPlaceScene scene("prefab-in-place-mixed");
    REQUIRE(scene.ready);
    LogCount reason(TopRootReason);
    const Guid guids[] = {FirstInstance, SecondInstance, ThirdInstance};
    PrefabInstanceId ids[3];
    ObjectHandle links[3];
    for (usize index = 0; index < 3; ++index) {
        auto placed =
            scene.Place(guids[index], At(FirstX * static_cast<double>(index + 1), 0.0, 0.0));
        REQUIRE(placed);
        ids[index] = placed.Value();
        links[index] = LinkTo(scene, scene.Node(ids[index], scene.mainNode));
        REQUIRE(!links[index].IsNull());
    }

    REQUIRE(DetachRoot(scene, RootOf(scene.Edit(), scene.Node(ids[2], scene.ownerNode))));
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(MoveArchetypeRoot(scene));
    REQUIRE(scene.Resave());

    Array<PrefabRebaseResult> results(scene.Alloc());
    PrefabRebaseStats stats;
    PrefabRebaseOptions options;
    options.stats = &stats;
    REQUIRE(RebaseWorld(scene.save.side, {}, results, options));
    REQUIRE(results.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        const PrefabRebaseResult* result = ResultOf(results, ids[index]);
        REQUIRE(result != nullptr);
        if (index < 2) {
            CheckInPlace(*result, ids[index]);
        } else {
            CheckRespawn(scene.Prefabs(), *result, ids[index]);
            CHECK(reason.Count() == 1);
        }

        const ObjectHandle main = scene.Node(result->current, scene.mainNode);
        CHECK(ValueOf(scene.Edit(), main) == RevisedValue);
        CHECK(TargetsOf(scene.Edit(), links[index]).strong == main);
    }

    CHECK(stats.bodyWalks == 1);
    CHECK(stats.inPlace == 2);
    CHECK(stats.rebased == 3);
}

// 모두 제자리면 본문을 훑지 않고 본문 참조가 그대로다.
TEST(PrefabInPlace_AllInPlaceNoWalk) {
    InPlaceScene scene("prefab-in-place-no-walk");
    REQUIRE(scene.ready);
    auto first = scene.Place(FirstInstance);
    auto second = scene.Place(SecondInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(first && second);
    const ObjectHandle firstMain = scene.Node(first.Value(), scene.mainNode);
    const ObjectHandle secondMain = scene.Node(second.Value(), scene.mainNode);
    const ObjectHandle firstLink = LinkTo(scene, firstMain);
    const ObjectHandle secondLink = LinkTo(scene, secondMain);
    REQUIRE(!firstLink.IsNull() && !secondLink.IsNull());
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    Array<PrefabRebaseResult> results(scene.Alloc());
    PrefabRebaseStats stats;
    PrefabRebaseOptions options;
    options.stats = &stats;
    REQUIRE(RebaseWorld(scene.save.side, {}, results, options));
    REQUIRE(results.Size() == 2);
    for (const PrefabRebaseResult& result : results) {
        CheckInPlace(result, result.old);
    }

    CHECK(TargetsOf(scene.Edit(), firstLink).strong == firstMain);
    CHECK(TargetsOf(scene.Edit(), secondLink).strong == secondMain);
    CHECK(stats.bodyWalks == 0);
    CHECK(stats.inPlace == 2);
    CHECK(stats.rebased == 2);
}

// 제자리 뒤 before로 RespawnPrefabPlacementInstance하면 옛 원형 값·키의 새 id다.
TEST(PrefabInPlace_UndoRespawns) {
    InPlaceScene scene("prefab-in-place-undo");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ContentHash oldKey = scene.Prefabs().FindInstance(placed.Value())->resolvedRevision;
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseOptions options;
    options.before = true;
    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result, options));
    CheckInPlace(result, placed.Value());
    REQUIRE(result.before.archetype.Get() != nullptr);

    PrefabRebaseResult undo(scene.Alloc());
    REQUIRE(RespawnPrefabPlacementInstance(*scene.save.side.sync, {}, result.current, result.before,
                                           options, undo));
    CHECK(undo.rebased);
    CHECK(!undo.inPlace);
    CHECK(undo.current != placed.Value());
    CHECK(scene.Prefabs().FindInstance(placed.Value()) == nullptr);
    const PrefabInstanceRecord* record = scene.Prefabs().FindInstance(undo.current);
    REQUIRE(record != nullptr);
    CHECK(record->resolvedRevision == oldKey);
    CHECK(ValueOf(scene.Edit(), scene.Node(undo.current, scene.mainNode)) == BaseValue);
}

// 제자리 뒤 배치 기록(저장 sync가 쓰는 Capture)의 baseRevision이 새 원형 키다.
TEST(PrefabInPlace_SaveWritesNewRevision) {
    InPlaceScene scene("prefab-in-place-save-revision");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ContentHash oldKey = scene.Prefabs().FindInstance(placed.Value())->resolvedRevision;
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    auto archetype = scene.CurrentArchetype();
    REQUIRE(archetype.Get() != nullptr);
    PrefabPlacement captured(scene.Alloc());
    REQUIRE(CapturePrefabPlacement(scene.Prefabs(), placed.Value(), {}, captured));
    CHECK(captured.baseRevision == archetype->ResolvedRevision());
    CHECK(captured.baseRevision != oldKey);
}

// 같은 override의 두 인스턴스를 제자리·강제 다시 spawn으로 각각 전파하면 수집 집합(override 단위와
// 그 지금 값)이 같다.
TEST(PrefabInPlace_CollectMatchesRespawn) {
    InPlaceScene scene("prefab-in-place-collect-match");
    REQUIRE(scene.ready);
    auto first = scene.Place(FirstInstance);
    auto second = scene.Place(SecondInstance);
    REQUIRE(first && second);
    const TextAssignment instanceScore[] = {
        {AssignmentKind::Set, InstanceScoreKey, InstanceScoreText, 0}};
    const PrefabInstanceId placedIds[] = {first.Value(), second.Value()};
    for (const PrefabInstanceId id : placedIds) {
        REQUIRE(SetValue(scene.Edit(), scene.Node(id, scene.mainNode), InstanceValue));
        REQUIRE(SetScore(scene.Edit(), scene.Node(id, scene.sideNode), InstanceScore));
        REQUIRE(
            AssignText(scene.Edit(), scene.Node(id, scene.mainNode), instanceScore, scene.Alloc()));
    }

    const TextAssignment revisedScore[] = {
        {AssignmentKind::Set, RevisedScoreKey, RevisedScoreText, 0}};
    REQUIRE(AssignText(scene.Edit(), scene.main, revisedScore, scene.Alloc()));
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(MoveArchetypeRoot(scene));
    REQUIRE(scene.Resave());

    PrefabRebaseResult inPlace(scene.Alloc());
    REQUIRE(scene.Rebase(first.Value(), inPlace));
    CheckInPlace(inPlace, first.Value());
    PrefabRebaseResult respawned(scene.Alloc());
    REQUIRE(scene.Rebase(second.Value(), respawned, RespawnOnlyOptions()));
    CheckRespawn(scene.Prefabs(), respawned, second.Value());

    PrefabPlacement a(scene.Alloc());
    PrefabPlacement b(scene.Alloc());
    REQUIRE(CapturePrefabPlacement(scene.Prefabs(), inPlace.current, {}, a));
    REQUIRE(CapturePrefabPlacement(scene.Prefabs(), respawned.current, {}, b));
    CHECK(!a.overrides.values.IsEmpty());
    CHECK(!a.overrides.keys.IsEmpty());
    CHECK(prefab_override_test::SameSets(a.overrides, b.overrides));
    CHECK(a.baseRevision == b.baseRevision);
}

// 본문 → 중첩 교차 참조 대상이 바뀌면 제자리이고 새 대상 노드(이 인스턴스의 중첩 노드)를 가리킨다.
TEST(PrefabInPlace_CrossReferenceTarget) {
    SaveScene save("prefab-in-place-cross-reference");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    REQUIRE(save.NewPrefab(CrossId, CrossPath));
    PrefabWorld& prefabs = *save.side.prefabs;
    World& world = *save.side.world;
    auto nested = save.Place(NestedPairNode, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const ObjectHandle body = save.Spawn<PrefabOverrideActor>();
    REQUIRE(!body.IsNull());
    REQUIRE(SetPartner(world, body, NodeOf(prefabs, nested.Value(), authors.nodes.holder)));
    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {body};
    REQUIRE(save.Save(save.Input(ids, roots), CrossId));
    auto placed = save.Place(FirstInstance, CrossId, Transform{});
    REQUIRE(placed);
    const ObjectHandle instanceBody = NodeOf(prefabs, placed.Value(), EntityOf(world, body));
    REQUIRE(!instanceBody.IsNull());
    auto holder = LayerNodeOf(prefabs, placed.Value(), authors.nodes.holder, NestedPairNode);
    auto target = LayerNodeOf(prefabs, placed.Value(), authors.nodes.target, NestedPairNode);
    REQUIRE(holder && target);
    REQUIRE(PartnerOf(world, instanceBody) == holder.Value());

    REQUIRE(SetPartner(world, body, NodeOf(prefabs, nested.Value(), authors.nodes.target)));
    REQUIRE(save.Save(save.Input(ids, roots), CrossId));
    PrefabRebaseResult result(save.scene.env.allocator);
    REQUIRE(RebaseOne(save, placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(PartnerOf(world, instanceBody) == target.Value());
}

// 세션 fill이 준 추가 Actor는 제자리 갱신에 건드리지 않는다(같은 handle·값), 원형 노드는 새 값이다.
TEST(PrefabInPlace_AddedNodeUntouched) {
    SaveScene save("prefab-in-place-added-node");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    REQUIRE(SaveVariant(save, PairId));

    OpenWorld open(save);
    REQUIRE(open.ready);
    Allocator& allocator = save.scene.env.allocator;
    PrefabWorld& opened = *open.side.prefabs;
    World& other = *open.side.world;
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session, VariantId));
    const PrefabInstanceId edit = session.Variant();
    SpawnParams params;
    params.level = open.side.level;
    auto actor = other.SpawnActor<SaveActor>(params);
    REQUIRE(actor);
    REQUIRE(SetScore(other, actor.Value(), SessionScore));

    REQUIRE(SetScore(*save.side.world, authors.holder, RevisedHolderScore));
    REQUIRE(ResavePair(save, authors));
    SessionRootsFill fill;
    fill.session = &session;
    fill.roots[0] = actor.Value();
    PrefabEditSession* const sessions[] = {&session};
    Array<PrefabRebaseResult> results(allocator);
    REQUIRE(RebaseWorld(open.side, sessions, results, {}, fill.Inputs()));
    REQUIRE(results.Size() == 1);
    CheckInPlace(results[0], edit);
    CHECK(session.Variant() == edit);
    CHECK(ScoreOf(other, actor.Value()) == SessionScore);
    CHECK(ScoreOf(other, NodeOf(opened, edit, authors.nodes.holder)) == RevisedHolderScore);
}

// RebindInstanceArchetype: 같은 모양 원형은 받고, 모양이 다른 원형·null은 InvalidArgument, 낡은
// id는 StaleHandle이다.
TEST(PrefabPlacement_RebindRejectsShape) {
    InPlaceScene scene("prefab-in-place-rebind");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const SharedPtr<const PrefabArchetype> current = scene.CurrentArchetype();
    REQUIRE(current.Get() != nullptr);
    CHECK(scene.Prefabs().RebindInstanceArchetype(placed.Value(), current));

    const ObjectHandle extra = scene.save.Spawn<SaveActor>();
    const ObjectHandle roots[] = {scene.main, scene.side, scene.owner, extra};
    REQUIRE(scene.Resave(roots));
    const SharedPtr<const PrefabArchetype> grown = scene.CurrentArchetype();
    REQUIRE(grown.Get() != nullptr);
    auto shape = scene.Prefabs().RebindInstanceArchetype(placed.Value(), grown);
    REQUIRE(!shape);
    CHECK(shape.Error() == ErrorCode::InvalidArgument);
    auto empty =
        scene.Prefabs().RebindInstanceArchetype(placed.Value(), SharedPtr<const PrefabArchetype>{});
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Prefabs().FindInstance(placed.Value())->archetype.Get() == current.Get());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckRespawn(scene.Prefabs(), result, placed.Value());
    auto stale = scene.Prefabs().RebindInstanceArchetype(placed.Value(), grown);
    REQUIRE(!stale);
    CHECK(stale.Error() == ErrorCode::StaleHandle);
}

} // namespace rocks::prefab_placement_test::in_place_respawn_file
