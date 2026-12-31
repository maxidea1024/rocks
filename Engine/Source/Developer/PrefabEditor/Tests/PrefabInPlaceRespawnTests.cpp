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
constexpr const char* FrameReason = "an anchored root has another anchor frame";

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

// scene의 sync를 fill로 다시 만든다.
bool ResetSync(InPlaceScene& scene, const PrefabPlacementInputs& inputs) noexcept {
    scene.save.side.sync.Reset();
    auto synced = PrefabPlacementSync::Create(scene.Alloc(), *scene.save.side.placements, inputs);
    if (!synced) {
        return false;
    }

    scene.save.side.sync = Move(synced.Value());
    return true;
}

// 레벨 인스턴스에 Actor 하나를 addedRoots로 주는 sync fill이다(all이면 모든 인스턴스에 같은 Actor
// — 계약 위반 겹침).
struct RootFill {
    static Result<Guid> Lookup(ObjectHandle handle, void* user) noexcept {
        const auto* self = static_cast<const RootFill*>(user);
        return Result<Guid>::Success(handle == self->roots[0] ? AddedNode : Guid{});
    }

    static Result<void> Fill(PrefabInstanceId, const PrefabInstanceRecord& record,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        auto* self = static_cast<RootFill*>(user);
        if (self->all || record.instanceGuid == FirstInstance) {
            input.addedRoots = self->roots;
            input.guids = PrefabNodeGuids{&RootFill::Lookup, self};
        }

        return Result<void>::Success();
    }

    // fill Actor의 NodeGuid다.
    static constexpr Guid AddedNode{0x46494c4cull, 1};
    ObjectHandle roots[1];
    bool all = false;
};

// 같은 편집을 한 두 인스턴스를 제자리(inPlace)·강제 다시 spawn(respawned)으로 전파한 뒤 수집
// 집합(override 단위와 그 지금 값)과 저장 키가 같은지 본다(16.27절 R3 차등 도우미).
void CheckSameAsRespawn(InPlaceScene& scene, PrefabInstanceId inPlace,
                        PrefabInstanceId respawned) noexcept {
    PrefabPlacement a(scene.Alloc());
    PrefabPlacement b(scene.Alloc());
    REQUIRE(CapturePrefabPlacement(scene.Prefabs(), inPlace, {}, a));
    REQUIRE(CapturePrefabPlacement(scene.Prefabs(), respawned, {}, b));
    CHECK(prefab_override_test::SameSets(a.overrides, b.overrides));
    CHECK(a.baseRevision == b.baseRevision);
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

// 묶어 저장하는 배열(Packed)이 원형에서 바뀌면 고치지 않은 인스턴스는 다시 spawn해 새 원형 값을
// 받는다(struct 원소 배열은 저장 형식과 상관없이 제자리로 재생하지 못하는 값이다 — 16장 C3). 고친
// 인스턴스는 그 단위를 쓸 일이 없어 제자리이고 제 값을 지킨다. 원형 본문은 묶음, 인스턴스 기록은
// 태그형이라 두 형식의 비교가 틀리면 고치지 않은 배열이 override로 굳는다(Docs/Design/
// PackedStructArray.ko.md 6.2절).
TEST(PrefabInPlace_PackedArrayRespawns) {
    InPlaceScene scene("prefab-in-place-packed");
    REQUIRE(scene.ready);
    REQUIRE(SetPoints(scene.Edit(), scene.main, BaseValue));
    REQUIRE(scene.Resave());
    auto plain = scene.Place(FirstInstance);
    auto edited = scene.Place(SecondInstance);
    REQUIRE((plain && edited));
    REQUIRE(PointsAre(scene.Edit(), scene.Node(plain.Value(), scene.mainNode), BaseValue));
    const ObjectHandle editedMain = scene.Node(edited.Value(), scene.mainNode);
    REQUIRE(!editedMain.IsNull());
    REQUIRE(SetPoints(scene.Edit(), editedMain, InstanceValue));
    REQUIRE(SetPoints(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    LogCount reason(StructureReason);
    PrefabRebaseResult plainResult(scene.Alloc());
    REQUIRE(scene.Rebase(plain.Value(), plainResult));
    CheckRespawn(scene.Prefabs(), plainResult, plain.Value());
    CHECK(reason.Count() == 1);
    CHECK(PointsAre(scene.Edit(), scene.Node(plainResult.current, scene.mainNode), RevisedValue));

    PrefabRebaseResult editedResult(scene.Alloc());
    REQUIRE(scene.Rebase(edited.Value(), editedResult));
    CheckInPlace(editedResult, edited.Value());
    CHECK(reason.Count() == 1);
    CHECK(PointsAre(scene.Edit(), editedMain, InstanceValue));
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

// 앵커를 잃은 최상위 root(밖 root에 붙였다 뗌)가 있는 인스턴스는 원형 relativeTransform이 바뀌면
// 다시 spawn이다(C3 — 앵커 없는 최상위 root의 transform은 제자리로 쓰지 않는다).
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

// 옛 타입 버전 행의 값 항목(검토 — spawn이 적용하지 않음)은 덮지 않는다: 원형 값 변경이 새 값으로
// 들어가고, 다시 spawn한 쌍둥이와 값·수집 집합이 같으며 검토 항목은 옛 행과 함께 남는다.
TEST(PrefabInPlace_ReviewEntryNotCovering) {
    InPlaceScene scene("prefab-in-place-review-entry");
    REQUIRE(scene.ready);
    auto source = scene.Place(FirstInstance);
    REQUIRE(source);
    REQUIRE(SetValue(scene.Edit(), scene.Node(source.Value(), scene.mainNode), InstanceValue));
    PrefabPlacement captured(scene.Alloc());
    REQUIRE(CapturePrefabPlacement(scene.Prefabs(), source.Value(), {}, captured));
    const Guid type = GeneratedType<PrefabOverrideActor>::Id();
    bool staled = false;
    for (PrefabTypeVersion& row : captured.overrides.typeVersions) {
        if (row.type == type) {
            ++row.version;
            staled = true;
        }
    }

    REQUIRE(staled);
    auto review =
        scene.save.Place(SecondInstance, ShapeId, At(FirstX, 0.0, 0.0), &captured.overrides);
    auto twin =
        scene.save.Place(ThirdInstance, ShapeId, At(FirstX, SecondY, 0.0), &captured.overrides);
    REQUIRE(review && twin);
    REQUIRE(ValueOf(scene.Edit(), scene.Node(review.Value(), scene.mainNode)) == BaseValue);
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseResult inPlace(scene.Alloc());
    REQUIRE(scene.Rebase(review.Value(), inPlace));
    CheckInPlace(inPlace, review.Value());
    PrefabRebaseResult respawned(scene.Alloc());
    REQUIRE(scene.Rebase(twin.Value(), respawned, RespawnOnlyOptions()));
    CheckRespawn(scene.Prefabs(), respawned, twin.Value());
    CHECK(ValueOf(scene.Edit(), scene.Node(review.Value(), scene.mainNode)) == RevisedValue);
    CHECK(ValueOf(scene.Edit(), scene.Node(respawned.current, scene.mainNode)) == RevisedValue);
    CheckSameAsRespawn(scene, review.Value(), respawned.current);

    PrefabPlacement after(scene.Alloc());
    REQUIRE(CapturePrefabPlacement(scene.Prefabs(), review.Value(), {}, after));
    CHECK(after.overrides.values.Size() == captured.overrides.values.Size());
    bool staleRow = false;
    for (const PrefabTypeVersion& row : after.overrides.typeVersions) {
        staleRow =
            staleRow || (row.type == type &&
                         row.version != GeneratedType<PrefabOverrideActor>::Schema().version);
    }

    CHECK(staleRow);
}

// 두 레벨 인스턴스에 fill이 같은 Actor를 주면 값만 바뀌어도(제자리 후보) 둘 다 InvalidArgument이고
// Actor와 두 인스턴스는 그대로다.
TEST(PrefabInPlace_SharedFillRejected) {
    InPlaceScene scene("prefab-in-place-shared-fill");
    REQUIRE(scene.ready);
    RootFill fill;
    fill.all = true;
    fill.roots[0] = scene.save.Spawn<SaveActor>();
    REQUIRE(SetScore(scene.Edit(), fill.roots[0], SessionScore));
    REQUIRE(ResetSync(scene, PrefabPlacementInputs{&RootFill::Fill, &fill}));
    auto first = scene.Place(FirstInstance);
    auto second = scene.Place(SecondInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(first && second);
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    Array<PrefabRebaseResult> results(scene.Alloc());
    auto rebased = RebaseWorld(scene.save.side, {}, results);
    REQUIRE(!rebased);
    CHECK(rebased.Error() == ErrorCode::InvalidArgument);
    REQUIRE(results.Size() == 2);
    for (const PrefabRebaseResult& result : results) {
        CHECK(result.error == ErrorCode::InvalidArgument);
        CHECK(!result.rebased);
        CHECK(!result.inPlace);
        CHECK(scene.Prefabs().FindInstance(result.old) != nullptr);
        CHECK(ValueOf(scene.Edit(), scene.Node(result.old, scene.mainNode)) == BaseValue);
    }

    CHECK(ScoreOf(scene.Edit(), fill.roots[0]) == SessionScore);
}

// 원형에서 다른 root에 붙어 있던 root를 인스턴스가 앵커 없이 떼면(수집 body 진단 — C4) 원형이 값만
// 바꿔도 다시 spawn이다.
TEST(PrefabInPlace_DetachedAttachedRootRespawns) {
    InPlaceScene scene("prefab-in-place-detached-attached");
    REQUIRE(scene.ready);
    LogCount reason(BodyIssueReason);
    const ObjectHandle child = scene.save.Spawn<SubobjectActor>();
    REQUIRE(!child.IsNull());
    const ObjectHandle ownerRoot = RootOf(scene.Edit(), scene.owner);
    REQUIRE(scene.Edit().With<SceneComponent>(
        RootOf(scene.Edit(), child),
        [&](SceneComponent& value) noexcept { return value.AttachTo(ownerRoot); }));
    const ObjectHandle roots[] = {scene.main, scene.side, scene.owner, child};
    REQUIRE(scene.Resave(roots));
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle childRoot =
        RootOf(scene.Edit(), scene.Node(placed.Value(), EntityOf(scene.Edit(), child)));
    REQUIRE(!childRoot.IsNull());
    REQUIRE(scene.Edit().With<SceneComponent>(
        childRoot, [](SceneComponent& value) noexcept { return value.Detach(); }));
    REQUIRE(scene.Edit().GetComponentAnchor(childRoot).Error() == ErrorCode::NotFound);
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave(roots));

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckRespawn(scene.Prefabs(), result, placed.Value());
    CHECK(reason.Count() == 1);
}

// 앵커 root의 앵커 frame이 경로 frame과 다르면(C4 frame 불일치) 원형이 값만 바꿔도 다시 spawn이다.
TEST(PrefabInPlace_FrameMismatchRespawns) {
    InPlaceScene scene("prefab-in-place-frame-mismatch");
    REQUIRE(scene.ready);
    LogCount reason(FrameReason);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle root = RootOf(scene.Edit(), scene.Node(placed.Value(), scene.ownerNode));
    auto anchor = scene.Edit().GetComponentAnchor(root);
    REQUIRE(anchor);
    const Transform step[] = {At(FirstX, 0.0, 0.0)};
    auto frame = MakeComponentAnchorFrame(step);
    REQUIRE(frame);
    REQUIRE(scene.Edit().SetComponentAnchor(root, anchor.Value(), frame.Value()));
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckRespawn(scene.Prefabs(), result, placed.Value());
    CHECK(reason.Count() == 1);
}

// 본문 → 중첩 노드 SoftEntityId 대상이 바뀌면 제자리이고 이 인스턴스의 새 대상 중첩 노드 Entity다.
TEST(PrefabInPlace_NestedSoftEntityId) {
    SaveScene save("prefab-in-place-nested-soft-entity");
    REQUIRE(save.ready);
    Authors authors;
    REQUIRE(AuthorAll(save, authors));
    REQUIRE(save.NewPrefab(CrossId, CrossPath));
    PrefabWorld& prefabs = *save.side.prefabs;
    World& world = *save.side.world;
    auto nested = save.Place(NestedPairNode, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const ObjectHandle body = save.Spawn<SaveActor>();
    REQUIRE(!body.IsNull());
    REQUIRE(SetSoftEntity(world, body,
                          EntityOf(world, NodeOf(prefabs, nested.Value(), authors.nodes.holder))));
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
    REQUIRE(SoftEntityOf(world, instanceBody) == EntityOf(world, holder.Value()));

    REQUIRE(SetSoftEntity(world, body,
                          EntityOf(world, NodeOf(prefabs, nested.Value(), authors.nodes.target))));
    REQUIRE(save.Save(save.Input(ids, roots), CrossId));
    PrefabRebaseResult result(save.scene.env.allocator);
    REQUIRE(RebaseOne(save, placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(SoftEntityOf(world, instanceBody) == EntityOf(world, target.Value()));
}

// fill Actor가 있는 레벨 인스턴스를 제자리로 갱신하면 Actor는 그대로이고, 저장 sync 기록은 그
// Actor를 추가 노드로 담고 새 원형 키를 쓴다.
TEST(PrefabInPlace_LevelFillSaveRecord) {
    InPlaceScene scene("prefab-in-place-level-fill-save");
    REQUIRE(scene.ready);
    RootFill fill;
    fill.roots[0] = scene.save.Spawn<SaveActor>();
    REQUIRE(SetScore(scene.Edit(), fill.roots[0], SessionScore));
    REQUIRE(ResetSync(scene, PrefabPlacementInputs{&RootFill::Fill, &fill}));
    auto placed = scene.Place();
    REQUIRE(placed);
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(ScoreOf(scene.Edit(), fill.roots[0]) == SessionScore);
    auto archetype = scene.CurrentArchetype();
    REQUIRE(archetype.Get() != nullptr);
    const ContentHash key = archetype->ResolvedRevision();
    REQUIRE(scene.save.side.Save());
    auto record = scene.Edit().With<Level>(scene.save.side.level, [&](Level& level) noexcept {
        for (const InstancedStruct<>& element : level.Placements()) {
            const PrefabPlacement* placement = element.Get<PrefabPlacement>();
            if (placement != nullptr && placement->instanceGuid == FirstInstance) {
                return placement->overrides.added.Size() == 1 && placement->baseRevision == key;
            }
        }

        return false;
    });
    REQUIRE(record);
    CHECK(record.Value());
}

// 값 종류 묶음 차등 시험: 같은 인스턴스 편집(Map key·struct 멤버)을 한 두 인스턴스에 원형이 참조·
// Map key 더하기·Name key·Set 원소·배열·struct 멤버를 바꾸면, 제자리와 강제 다시 spawn의 값과 수집
// 집합이 같다.
TEST(PrefabInPlace_DifferentialValueKinds) {
    InPlaceScene scene("prefab-in-place-differential");
    REQUIRE(scene.ready);
    auto first = scene.Place(FirstInstance);
    auto second = scene.Place(SecondInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(first && second);
    const TextAssignment instanceEdits[] = {
        {AssignmentKind::Set, InstanceScoreKey, InstanceScoreText, 0}};
    const PrefabInstanceId placedIds[] = {first.Value(), second.Value()};
    for (const PrefabInstanceId id : placedIds) {
        const ObjectHandle main = scene.Node(id, scene.mainNode);
        REQUIRE(AssignText(scene.Edit(), main, instanceEdits, scene.Alloc()));
        REQUIRE(
            ReadOverride<bool>(scene.Edit(), main, false, [](PrefabOverrideActor& actor) noexcept {
                actor.point.y = InstanceValue;
                return true;
            }));
    }

    const TextAssignment archetypeEdits[] = {
        {AssignmentKind::Set, RevisedScoreKey, RevisedScoreText, 0},
        {AssignmentKind::Set, "nameScores[Gold]", RevisedScoreText, 1},
        {AssignmentKind::Set, "words[\"alpha\"]", "", 2}};
    REQUIRE(AssignText(scene.Edit(), scene.main, archetypeEdits, scene.Alloc()));
    REQUIRE(ReadOverride<bool>(scene.Edit(), scene.main, false,
                               [](PrefabOverrideActor& actor) noexcept {
                                   actor.point.x = RevisedValue;
                                   actor.point.y = RevisedValue;
                                   return actor.numbers.TryPushBack(RevisedValue).IsOk();
                               }));
    REQUIRE(SetPartner(scene.Edit(), scene.main, scene.owner));
    REQUIRE(scene.Resave());

    PrefabRebaseResult inPlace(scene.Alloc());
    REQUIRE(scene.Rebase(first.Value(), inPlace));
    CheckInPlace(inPlace, first.Value());
    PrefabRebaseResult respawned(scene.Alloc());
    REQUIRE(scene.Rebase(second.Value(), respawned, RespawnOnlyOptions()));
    CheckRespawn(scene.Prefabs(), respawned, second.Value());
    CheckSameAsRespawn(scene, first.Value(), respawned.current);

    struct Seen {
        int32 x = 0;
        int32 y = 0;
        usize numbers = 0;
        usize words = 0;
        usize nameScores = 0;
    };

    auto seen = [&](PrefabInstanceId id) noexcept {
        Seen out;
        auto read = scene.Edit().With<PrefabOverrideActor>(
            scene.Node(id, scene.mainNode), [&](PrefabOverrideActor& actor) noexcept {
                out = Seen{actor.point.x, actor.point.y, actor.numbers.Size(), actor.words.Count(),
                           actor.nameScores.Count()};
                return true;
            });
        CHECK(read);
        return out;
    };

    const Seen a = seen(first.Value());
    const Seen b = seen(respawned.current);
    CHECK(a.x == RevisedValue);
    CHECK(a.y == InstanceValue);
    CHECK(a.x == b.x);
    CHECK(a.y == b.y);
    CHECK(a.numbers == 1);
    CHECK(a.numbers == b.numbers);
    CHECK(a.words == 1);
    CHECK(a.words == b.words);
    CHECK(a.nameScores == 1);
    CHECK(a.nameScores == b.nameScores);
    CHECK(ScoreAt(scene.Edit(), scene.Node(first.Value(), scene.mainNode), 1) == 10);
    CHECK(ScoreAt(scene.Edit(), scene.Node(first.Value(), scene.mainNode), 3) == 30);
    CHECK(ScoreAt(scene.Edit(), scene.Node(respawned.current, scene.mainNode), 1) == 10);
    CHECK(ScoreAt(scene.Edit(), scene.Node(respawned.current, scene.mainNode), 3) == 30);
    CHECK(PartnerOf(scene.Edit(), scene.Node(first.Value(), scene.mainNode)) ==
          scene.Node(first.Value(), scene.ownerNode));
    CHECK(PartnerOf(scene.Edit(), scene.Node(respawned.current, scene.mainNode)) ==
          scene.Node(respawned.current, scene.ownerNode));
}

// FindPrefabNode: 지운 노드는 파괴 대기(Settle 전)와 회수 전 파괴 요청(Settle 뒤) 모두 Destroyed다.
TEST(PrefabPlacement_FindDestroyedNode) {
    InPlaceScene scene("prefab-in-place-find-destroyed");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle side = scene.Node(placed.Value(), scene.sideNode);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    REQUIRE(SetPartner(scene.Edit(), main, ObjectHandle{}));
    REQUIRE(scene.Edit().DestroyActor(side));
    auto pending = FindPrefabNode(scene.Prefabs(), placed.Value(), scene.sideNode);
    REQUIRE(!pending);
    CHECK(pending.Error() == ErrorCode::Destroyed);
    REQUIRE(scene.Edit().Settle());
    auto requested = FindPrefabNode(scene.Prefabs(), placed.Value(), scene.sideNode);
    REQUIRE(!requested);
    CHECK(requested.Error() == ErrorCode::Destroyed);
}

} // namespace rocks::prefab_placement_test::in_place_respawn_file
