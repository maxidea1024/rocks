#include <PrefabEditor/PrefabRebase.h>
#include "PrefabUnpackOneLevelTestScene.h"

// 한 층 풀기 되돌리기 시험이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.10절 PF7e3b2b): 나눈
// 상태는 J 루트 앵커 되쓰기 → UnsplitInstance → 출처 → 본문 앵커 순서로 되돌린다. J는 열쇠로 다시
// 찾고(J id가 바뀌어도 된다), 원형·revision·overrides·다시 건 앵커가 나눌 때와 달라졌으면 거부하고
// 아무것도 바꾸지 않는다. 저장 byte가 풀기 전·뒤와 같고 J는 저장·다시 열기 뒤에도 전파를 받는다.
namespace rocks::prefab_placement_test::one_level_restore_file {

using namespace layered_test;
using namespace one_level_test;

namespace {

// 앵커를 옮겨 놓는 시험 위치다.
constexpr double OneRestoreMovedX = 7.0;
// 다시 저장한 Leaf의 score다(제자리 갱신 시험).
constexpr int32 OneRestoreRevisedScore = 83;

// 저장한 레벨 본문 byte다.
bool OneRestoreBody(SaveScene& save, Array<uint8>& out) noexcept {
    return save.side.Save().IsOk() && save.scene.Body(out);
}

bool OneRestoreSame(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

Result<void> OneRestoreOf(SaveScene& save, PrefabUnpackState& state, PrefabUnpackRestoreResult& out,
                          AssetDiagnostic* failure = nullptr) noexcept {
    return RestorePrefabUnpack(*save.side.sync, {}, state, out, failure);
}

Result<void> OneRestoreUnpack(SaveScene& save, PrefabInstanceId id, PrefabUnpackResult& out,
                              PrefabUnpackMode mode = PrefabUnpackMode::Outermost) noexcept {
    PrefabUnpackOptions options = OneLevelOptions(save);
    options.mode = mode;
    return UnpackPrefabInstance(*save.side.placements, {}, id, out, nullptr, options);
}

// 되돌리기가 거부되고(InvalidArgument) 나눈 상태·J가 그대로인지 본다.
bool OneRestoreRefused(SaveScene& save, PrefabUnpackState& state, ObjectHandle jActor,
                       PrefabInstanceId j) noexcept {
    PrefabUnpackRestoreResult out(save.scene.env.allocator);
    AssetDiagnostic failure;
    const ErrorCode error = OneLevelErrorOf(OneRestoreOf(save, state, out, &failure));
    const bool same = error == ErrorCode::InvalidArgument &&
                      failure.error == ErrorCode::InvalidArgument && !out.restored.IsValid() &&
                      state.split.original.record.Get() != nullptr &&
                      save.side.prefabs->InstanceOf(jActor) == j;
    if (!same) {
        printf("  restore error %u\n", static_cast<uint32>(error));
    }

    return same;
}

} // namespace

// 되돌리기 왕복: 풀고 되돌리면 같은 handle이 원래 인스턴스로 돌아오고(J 항목은 빠짐) 루트
// 앵커·출처가 풀기 전과 같으며 저장 byte가 풀기 전과 같다. 다시 하기(redo)는 풀기 뒤 byte를 낸다.
TEST(PrefabUnpackOneLevelRestore_RoundTrip) {
    OneLevelScene scene("prefab-unpack-one-level-restore");
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    const ObjectHandle body = OneLevelBodyOf(prefabs, scene.id, scene.nodes.body);
    const ObjectHandle leafRoot =
        OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafRoot);
    REQUIRE(!body.IsNull());
    REQUIRE(!leafRoot.IsNull());
    const ObjectHandle root = RootOf(world, leafRoot);
    auto anchor = world.GetComponentAnchor(root);
    auto bodyAnchor = world.GetComponentAnchor(RootOf(world, body));
    REQUIRE(anchor);
    REQUIRE(bodyAnchor);
    Array<uint8> packed(allocator);
    REQUIRE(OneRestoreBody(save, packed));

    PrefabUnpackResult result(allocator);
    REQUIRE(OneRestoreUnpack(save, scene.id, result));
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceId j = result.remaining[0];
    CHECK(result.before.remainingChecks.Size() == 1);
    Array<uint8> unpacked(allocator);
    REQUIRE(OneRestoreBody(save, unpacked));
    CHECK(!OneRestoreSame(packed, unpacked));

    PrefabUnpackRestoreResult restored(allocator);
    REQUIRE(OneRestoreOf(save, result.before, restored));
    CHECK(restored.restored.IsValid());
    CHECK(!restored.rebase.rebased);
    CHECK(prefabs.FindInstance(j) == nullptr);
    CHECK(prefabs.InstanceOf(leafRoot) == restored.restored);
    CHECK(prefabs.InstanceOf(body) == restored.restored);
    CHECK(OneLevelOriginOf(world, body) == ObjectOrigin::PrefabNode);
    auto back = world.GetComponentAnchor(root);
    auto bodyBack = world.GetComponentAnchor(RootOf(world, body));
    REQUIRE(back);
    REQUIRE(bodyBack);
    CHECK(OneLevelSameBits(back.Value(), anchor.Value()));
    CHECK(OneLevelSameBits(bodyBack.Value(), bodyAnchor.Value()));
    CHECK(result.before.split.original.record.Get() == nullptr);
    CHECK(result.before.reanchored.IsEmpty());
    CHECK(result.before.remainingChecks.IsEmpty());
    Array<uint8> again(allocator);
    REQUIRE(OneRestoreBody(save, again));
    CHECK(OneRestoreSame(packed, again));

    // redo.
    PrefabUnpackResult redo(allocator);
    REQUIRE(OneRestoreUnpack(save, restored.restored, redo));
    Array<uint8> redone(allocator);
    REQUIRE(OneRestoreBody(save, redone));
    CHECK(OneRestoreSame(unpacked, redone));
}

// J 다시 풀기: J를 완전히 푼 동안에는 원래 풀기를 되돌릴 수 없고(J Actor가 영속 목록 끝에 붙어
// 본문 순서가 어긋난다 — J 없음 거부는 RejectsRemainingGone), J 풀기를 먼저 되돌리면 J id가
// 바뀌어도 열쇠로 찾아 원래 풀기를 되돌린다.
TEST(PrefabUnpackOneLevelRestore_ReunpackRemaining) {
    OneLevelScene scene("prefab-unpack-one-level-restore-reunpack");
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    const ObjectHandle leafRoot =
        OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafRoot);
    REQUIRE(!leafRoot.IsNull());
    Array<uint8> packed(allocator);
    REQUIRE(OneRestoreBody(save, packed));
    PrefabUnpackResult result(allocator);
    REQUIRE(OneRestoreUnpack(save, scene.id, result));
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceId j = result.remaining[0];

    PrefabUnpackResult inner(allocator);
    REQUIRE(OneRestoreUnpack(save, j, inner, PrefabUnpackMode::Completely));
    CHECK(!prefabs.InstanceOf(leafRoot).IsValid());
    PrefabUnpackRestoreResult refused(allocator);
    CHECK(OneLevelErrorOf(OneRestoreOf(save, result.before, refused)) ==
          ErrorCode::InvalidArgument);
    CHECK(result.before.split.original.record.Get() != nullptr);

    PrefabUnpackRestoreResult innerBack(allocator);
    REQUIRE(OneRestoreOf(save, inner.before, innerBack));
    CHECK(!(innerBack.restored == j));
    CHECK(prefabs.InstanceOf(leafRoot) == innerBack.restored);

    PrefabUnpackRestoreResult restored(allocator);
    REQUIRE(OneRestoreOf(save, result.before, restored));
    CHECK(prefabs.InstanceOf(leafRoot) == restored.restored);
    CHECK(prefabs.FindInstance(innerBack.restored) == nullptr);
    Array<uint8> again(allocator);
    REQUIRE(OneRestoreBody(save, again));
    CHECK(OneRestoreSame(packed, again));
}

// J가 없으면(완전히 풀었고 되돌리지 않음) 원래 풀기를 되돌리지 않는다. J 확인이 본문 확인보다
// 먼저라 거부 까닭은 J 없음이다(본문이 없는 Outer).
TEST(PrefabUnpackOneLevelRestore_RejectsRemainingGone) {
    SaveScene save("prefab-unpack-one-level-restore-gone");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    auto nested = save.Place(OneLevelNested, OneLevelLeafId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const PrefabInstanceId ids[] = {nested.Value()};
    REQUIRE(save.Save(save.Input(ids), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, nested.Value()));
    auto placed = save.Place(OneLevelFirst, OuterId, At(0.0, SecondY, 0.0));
    REQUIRE(placed);
    PrefabUnpackResult result(allocator);
    REQUIRE(OneRestoreUnpack(save, placed.Value(), result));
    REQUIRE(result.remaining.Size() == 1);
    CHECK(result.actors == 0);
    PrefabUnpackResult inner(allocator);
    REQUIRE(OneRestoreUnpack(save, result.remaining[0], inner, PrefabUnpackMode::Completely));
    const usize instances = prefabs.InstanceCount();

    LogCount gone("a remaining nested instance is gone");
    PrefabUnpackRestoreResult refused(allocator);
    CHECK(OneLevelErrorOf(OneRestoreOf(save, result.before, refused)) ==
          ErrorCode::InvalidArgument);
    CHECK(gone.Count() == 1);
    CHECK(result.before.split.original.record.Get() != nullptr);
    CHECK(prefabs.InstanceCount() == instances);
}

// 본문 앵커 되쓰기 실패(첫 본문 앵커 되쓰기의 relative 변경 통지 관찰자가 다음 본문 Component에
// 앵커를 거는 계약 위반 — 그 RestoreComponentAnchor가 "앵커가 이미 있음"으로 실패): 다시 나누지
// 않고 오류를 돌려준다. 원래 인스턴스는 추적된 채(out.restored)이고 J는 빠졌으며 state는
// 빈다.
TEST(PrefabUnpackOneLevelRestore_BodyAnchorFailureKeepsTracked) {
    OneLevelScene scene("prefab-unpack-one-level-restore-body-anchor");
    scene.secondBody = true;
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    const ObjectHandle body = OneLevelBodyOf(prefabs, scene.id, scene.nodes.body);
    REQUIRE(!body.IsNull());
    PrefabUnpackResult result(allocator);
    REQUIRE(OneRestoreUnpack(save, scene.id, result));
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceId j = result.remaining[0];
    PrefabUnpackState& state = result.before;
    REQUIRE(state.anchors.Size() >= 2);
    const ObjectHandle first = state.anchors[0].component;
    const ObjectHandle second = state.anchors[1].component;

    bool armed = true;
    ErrorCode intruded = ErrorCode::NotFound;
    auto subscribed = world.Objects().TrySubscribeAll(
        world.Access(), first, FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            if (armed) {
                armed = false;
                auto put = world.SetComponentAnchor(second, Transform::Identity());
                intruded = put ? ErrorCode::None : put.Error();
            }
        }));
    REQUIRE(subscribed);

    PrefabUnpackRestoreResult restored(allocator);
    AssetDiagnostic failure;
    CHECK(OneLevelErrorOf(OneRestoreOf(save, state, restored, &failure)) != ErrorCode::None);
    CHECK(intruded == ErrorCode::None);
    CHECK(restored.restored.IsValid());
    CHECK(prefabs.InstanceOf(body) == restored.restored);
    CHECK(prefabs.FindInstance(j) == nullptr);
    CHECK(state.split.original.record.Get() == nullptr);
    CHECK(state.origins.IsEmpty() && state.anchors.IsEmpty() && state.reanchored.IsEmpty());
    CHECK(OneLevelOriginOf(world, body) == ObjectOrigin::PrefabNode);
    CHECK(world.Objects().Unsubscribe(world.Access(), subscribed.Value()));
}

// 되돌리기 거부(바꾸기 전 확인·UnsplitInstance 실패 뒤 앵커 되돌림): J 루트 앵커 바뀜, 본문 부분
// 트리에 Component 더함, J Actor 파괴 — 모두 InvalidArgument이고 나눈 상태·J가 그대로다. 앞 둘은
// 어긋남을 되돌리면 다시 거부되지 않는 상태가 된다.
TEST(PrefabUnpackOneLevelRestore_RejectsDrift) {
    OneLevelScene scene("prefab-unpack-one-level-restore-drift");
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    const ObjectHandle body = OneLevelBodyOf(prefabs, scene.id, scene.nodes.body);
    const ObjectHandle leafRoot =
        OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafRoot);
    const ObjectHandle leafA = OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafA);
    REQUIRE(!body.IsNull());
    REQUIRE(!leafRoot.IsNull());
    REQUIRE(!leafA.IsNull());
    PrefabUnpackResult result(allocator);
    REQUIRE(OneRestoreUnpack(save, scene.id, result));
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceId j = result.remaining[0];
    PrefabUnpackState& state = result.before;

    // J 루트 앵커 바뀜.
    const ObjectHandle root = RootOf(world, leafRoot);
    auto anchor = world.GetComponentAnchor(root);
    auto frame = world.GetComponentAnchorFrame(root);
    REQUIRE(anchor);
    REQUIRE(frame);
    REQUIRE(world.SetComponentAnchor(root, At(OneRestoreMovedX, 0.0, 0.0), frame.Value()));
    CHECK(OneRestoreRefused(save, state, leafRoot, j));
    REQUIRE(world.SetComponentAnchor(root, anchor.Value(), frame.Value()));

    // 본문 부분 트리에 Component 더함.
    auto extra = world.AddComponent<SaveComponent>(body);
    REQUIRE(extra);
    REQUIRE(world.Settle());
    CHECK(OneRestoreRefused(save, state, leafRoot, j));
    REQUIRE(world.DestroyComponent(extra.Value()));
    REQUIRE(world.Settle());

    // J Actor 파괴 — UnsplitInstance가 거부하고 되쓴 J 루트 앵커는 건 값으로 돌아온다.
    REQUIRE(world.DestroyActor(leafA));
    REQUIRE(world.Settle());
    CHECK(OneRestoreRefused(save, state, leafRoot, j));
    auto kept = world.GetComponentAnchor(root);
    REQUIRE(kept);
    CHECK(OneLevelSameBits(kept.Value(), anchor.Value()));
    CHECK(prefabs.FindInstance(j) != nullptr);
}

// 전파 제자리 갱신: J가 다시 저장한 Leaf 원형으로 제자리 갱신되면(원형·revision 바뀜) 원래 풀기를
// 되돌리지 않는다.
TEST(PrefabUnpackOneLevelRestore_RejectsInPlaceUpdate) {
    SaveScene save("prefab-unpack-one-level-restore-in-place");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    // Leaf 저작 Actor를 남겨 같은 노드로 다시 저장한다.
    REQUIRE(save.NewPrefab(OneLevelLeafId, OneLevelLeafPath));
    const ObjectHandle leaf[] = {save.Spawn<SubobjectActor>(), save.Spawn<SaveActor>()};
    REQUIRE(save.Save(MakePrefabBodySaveInput(leaf), OneLevelLeafId));
    const Guid leafRootNode = EntityOf(world, leaf[0]);
    auto nested =
        save.Place(OneLevelNested, OneLevelLeafId, Yawed(NestedYawRadians, At(FirstX, 0.0, 0.0)));
    REQUIRE(nested);
    const PrefabInstanceId ids[] = {nested.Value()};
    REQUIRE(save.Save(save.Input(ids), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, nested.Value()));
    auto placed = save.Place(OneLevelFirst, OuterId, At(0.0, SecondY, 0.0));
    REQUIRE(placed);
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    const Guid layer = OneLevelLayerOf(*record->archetype);
    const ObjectHandle leafRoot = OneLevelNodeOf(prefabs, placed.Value(), layer, leafRootNode);
    REQUIRE(!leafRoot.IsNull());
    PrefabUnpackResult result(allocator);
    REQUIRE(OneRestoreUnpack(save, placed.Value(), result));
    REQUIRE(result.remaining.Size() == 1);

    REQUIRE(SetScore(world, leaf[1], OneRestoreRevisedScore));
    REQUIRE(save.Save(MakePrefabBodySaveInput(leaf), OneLevelLeafId));
    PrefabRebaseResult rebased(allocator);
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, result.remaining[0], {}, rebased));
    REQUIRE(rebased.rebased);
    CHECK(rebased.inPlace);
    CHECK(OneRestoreRefused(save, result.before, leafRoot, rebased.current));
}

// J 전파: 풀고 저장해 다시 연 World에서 Leaf를 다시 저장하면 J가 새 원형을 받는다(J는 평범한 레벨
// 배치 인스턴스다).
TEST(PrefabUnpackOneLevelRestore_RemainingPropagates) {
    OneLevelScene scene("prefab-unpack-one-level-restore-propagates");
    REQUIRE(scene.Build());
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    const ObjectHandle leafRoot =
        OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafRoot);
    REQUIRE(!leafRoot.IsNull());
    const Guid rootEntity = EntityOf(world, leafRoot);
    PrefabUnpackResult result(allocator);
    REQUIRE(OneRestoreUnpack(save, scene.id, result));
    REQUIRE(result.remaining.Size() == 1);
    const Guid jGuid = prefabs.FindInstance(result.remaining[0])->instanceGuid;
    REQUIRE(save.side.Save());

    EditorSide reopened(save.scene);
    REQUIRE(reopened.Start(OneLevelReopenSalt));
    REQUIRE(reopened.Open());
    const ObjectHandle openedRoot = reopened.world->FindActorByEntityId(rootEntity);
    REQUIRE(!openedRoot.IsNull());
    const PrefabInstanceId opened = reopened.prefabs->InstanceOf(openedRoot);
    REQUIRE(opened.IsValid());
    CHECK(reopened.prefabs->FindInstance(opened)->instanceGuid == jGuid);

    // Leaf를 SaveActor 하나로 다시 저장한다(구조가 바뀌어 J가 다시 spawn된다).
    const ObjectHandle revised = save.Spawn<SaveActor>();
    const ObjectHandle roots[] = {revised};
    REQUIRE(save.Save(MakePrefabBodySaveInput(roots), OneLevelLeafId));
    Array<PrefabRebaseResult> results(allocator);
    REQUIRE(
        RebasePrefabWorldInstances(*reopened.placements, reopened.sync.Get(), {}, {}, {}, results));
    const PrefabRebaseResult* moved = nullptr;
    for (const PrefabRebaseResult& entry : results) {
        if (entry.old == opened) {
            moved = &entry;
        }
    }

    REQUIRE(moved != nullptr);
    CHECK(moved->rebased);
    const PrefabInstanceRecord* current = reopened.prefabs->FindInstance(moved->current);
    REQUIRE(current != nullptr);
    CHECK(current->instanceGuid == jGuid);
    CHECK(current->actors.Size() == 1);
}

// 직속 층 둘: J 둘 가운데 둘째만 완전히 풀고 되돌려 id가 바뀌어도 I 되돌리기는 J마다 열쇠로 지금
// id를 찾아(칸별로 고침) 원래 인스턴스로 되돌리고 저장 byte가 풀기 전과 같다.
TEST(PrefabUnpackOneLevelRestore_TwoRemainingOneMoved) {
    SaveScene save("prefab-unpack-one-level-restore-two");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    auto one = save.Place(OneLevelNested, OneLevelLeafId, At(FirstX, 0.0, 0.0));
    auto two = save.Place(OneLevelSecondNested, OneLevelLeafId,
                          Yawed(NestedYawRadians, At(0.0, FirstX, 0.0)));
    REQUIRE(one);
    REQUIRE(two);
    const PrefabInstanceId ids[] = {one.Value(), two.Value()};
    REQUIRE(save.Save(save.Input(ids), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, one.Value()));
    REQUIRE(OneLevelDestroyInstance(save, two.Value()));
    auto placed = save.Place(OneLevelFirst, OuterId, At(0.0, SecondY, 0.0));
    REQUIRE(placed);
    Array<uint8> packed(allocator);
    REQUIRE(OneRestoreBody(save, packed));

    PrefabUnpackResult result(allocator);
    REQUIRE(OneRestoreUnpack(save, placed.Value(), result));
    REQUIRE(result.remaining.Size() == 2);
    const PrefabInstanceId first = result.remaining[0];
    const PrefabInstanceId second = result.remaining[1];
    const PrefabInstanceRecord* secondRecord = prefabs.FindInstance(second);
    REQUIRE(secondRecord != nullptr);
    const ObjectHandle secondActor = secondRecord->actors[0];
    const ObjectHandle firstActor = prefabs.FindInstance(first)->actors[0];

    PrefabUnpackResult inner(allocator);
    REQUIRE(OneRestoreUnpack(save, second, inner, PrefabUnpackMode::Completely));
    PrefabUnpackRestoreResult innerBack(allocator);
    REQUIRE(OneRestoreOf(save, inner.before, innerBack));
    CHECK(!(innerBack.restored == second));
    CHECK(prefabs.InstanceOf(secondActor) == innerBack.restored);
    CHECK(prefabs.InstanceOf(firstActor) == first);

    PrefabUnpackRestoreResult restored(allocator);
    REQUIRE(OneRestoreOf(save, result.before, restored));
    CHECK(prefabs.InstanceOf(firstActor) == restored.restored);
    CHECK(prefabs.InstanceOf(secondActor) == restored.restored);
    CHECK(prefabs.FindInstance(first) == nullptr);
    CHECK(prefabs.FindInstance(innerBack.restored) == nullptr);
    Array<uint8> again(allocator);
    REQUIRE(OneRestoreBody(save, again));
    CHECK(OneRestoreSame(packed, again));
}

// 넘겨받은 객체 출처: variant 사슬에서 J가 넘겨받은 Component(V 추가 — 출처 InstanceAdded)는
// 되돌리면 PrefabNode로 돌아오고 저장 byte가 풀기 전과 같다.
TEST(PrefabUnpackOneLevelRestore_AdoptedOriginBack) {
    SaveScene save("prefab-unpack-one-level-restore-adopted");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorOuter(save, nodes));
    REQUIRE(OneLevelAuthorVariant(save, nodes));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    auto placed =
        save.Place(OneLevelFirst, VariantId, Yawed(NestedYawRadians, At(0.0, SecondY, 0.0)));
    REQUIRE(placed);
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    const Guid layer = OneLevelLayerOf(*record->archetype);
    const ObjectHandle leafRoot = OneLevelNodeOf(prefabs, placed.Value(), layer, nodes.leafRoot);
    REQUIRE(!leafRoot.IsNull());
    const ObjectHandle part = OneLevelSaveComponentOf(allocator, world, leafRoot);
    REQUIRE(!part.IsNull());
    Array<uint8> packed(allocator);
    REQUIRE(OneRestoreBody(save, packed));

    PrefabUnpackResult result(allocator);
    REQUIRE(OneRestoreUnpack(save, placed.Value(), result));
    REQUIRE(result.remaining.Size() == 1);
    CHECK(OneLevelOriginOf(world, part) == ObjectOrigin::InstanceAdded);

    PrefabUnpackRestoreResult restored(allocator);
    REQUIRE(OneRestoreOf(save, result.before, restored));
    CHECK(OneLevelOriginOf(world, part) == ObjectOrigin::PrefabNode);
    CHECK(prefabs.InstanceOf(leafRoot) == restored.restored);
    Array<uint8> again(allocator);
    REQUIRE(OneRestoreBody(save, again));
    CHECK(OneRestoreSame(packed, again));
}

// 한 층 풀기 안의 한 층 풀기: Outer → Mid → Leaf에서 I를 한 층 풀면 J(Mid)가 남고, J를 다시 한 층
// 풀면 K(Leaf)가 남는다. J 풀기를 되돌린 뒤(J id가 바뀜) I 풀기를 되돌리면 풀기 전과 같다.
TEST(PrefabUnpackOneLevelRestore_NestedOneLevel) {
    SaveScene save("prefab-unpack-one-level-restore-nested");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    REQUIRE(save.NewPrefab(OneLevelMidId, OneLevelMidPath));
    auto leaf =
        save.Place(OneLevelNested, OneLevelLeafId, Yawed(NestedYawRadians, At(FirstX, 0.0, 0.0)));
    REQUIRE(leaf);
    const ObjectHandle midBody = save.Spawn<SaveActor>();
    const PrefabInstanceId midIds[] = {leaf.Value()};
    const ObjectHandle midRoots[] = {midBody};
    REQUIRE(save.Save(save.Input(midIds, midRoots), OneLevelMidId));
    const Guid midBodyNode = EntityOf(world, midBody);
    REQUIRE(OneLevelDestroyInstance(save, leaf.Value()));
    REQUIRE(world.DestroyActor(midBody));
    auto mid = save.Place(OneLevelMiddle, OneLevelMidId, At(0.0, FirstX, 0.0));
    REQUIRE(mid);
    const ObjectHandle outerBody = save.Spawn<SubobjectActor>();
    const PrefabInstanceId outerIds[] = {mid.Value()};
    const ObjectHandle outerRoots[] = {outerBody};
    REQUIRE(save.Save(save.Input(outerIds, outerRoots), OuterId));
    REQUIRE(OneLevelDestroyInstance(save, mid.Value()));
    REQUIRE(world.DestroyActor(outerBody));
    REQUIRE(world.Settle());

    auto placed = save.Place(OneLevelFirst, OuterId, Yawed(NestedYawRadians, At(0.0, 0.0, 0.0)));
    REQUIRE(placed);
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    const Guid layer = OneLevelLayerOf(*record->archetype);
    const ObjectHandle midActor = OneLevelNodeOf(prefabs, placed.Value(), layer, midBodyNode);
    REQUIRE(!midActor.IsNull());
    Array<uint8> packed(allocator);
    REQUIRE(OneRestoreBody(save, packed));

    PrefabUnpackResult outer(allocator);
    REQUIRE(OneRestoreUnpack(save, placed.Value(), outer));
    REQUIRE(outer.remaining.Size() == 1);
    const PrefabInstanceId j = outer.remaining[0];
    const PrefabInstanceRecord* jRecord = prefabs.FindInstance(j);
    REQUIRE(jRecord != nullptr);
    CHECK(jRecord->asset == FixedId(OneLevelMidId));
    ObjectHandle leafActor;
    for (const ObjectHandle actor : jRecord->actors) {
        if (actor != midActor) {
            leafActor = actor;
        }
    }

    REQUIRE(!leafActor.IsNull());
    PrefabUnpackResult inner(allocator);
    REQUIRE(OneRestoreUnpack(save, j, inner));
    REQUIRE(inner.remaining.Size() == 1);
    const PrefabInstanceId k = inner.remaining[0];
    CHECK(prefabs.InstanceOf(leafActor) == k);
    CHECK(!prefabs.InstanceOf(midActor).IsValid());

    // I 되돌리기는 J가 없어(나뉨) 거부한다.
    PrefabUnpackRestoreResult refused(allocator);
    CHECK(OneLevelErrorOf(OneRestoreOf(save, outer.before, refused)) == ErrorCode::InvalidArgument);

    PrefabUnpackRestoreResult innerBack(allocator);
    REQUIRE(OneRestoreOf(save, inner.before, innerBack));
    CHECK(!(innerBack.restored == j));
    CHECK(prefabs.FindInstance(k) == nullptr);
    CHECK(prefabs.InstanceOf(midActor) == innerBack.restored);
    CHECK(prefabs.InstanceOf(leafActor) == innerBack.restored);

    PrefabUnpackRestoreResult restored(allocator);
    REQUIRE(OneRestoreOf(save, outer.before, restored));
    CHECK(prefabs.InstanceOf(midActor) == restored.restored);
    CHECK(prefabs.InstanceOf(leafActor) == restored.restored);
    Array<uint8> again(allocator);
    REQUIRE(OneRestoreBody(save, again));
    CHECK(OneRestoreSame(packed, again));
}

} // namespace rocks::prefab_placement_test::one_level_restore_file
