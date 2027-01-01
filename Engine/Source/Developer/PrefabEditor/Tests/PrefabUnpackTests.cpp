#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabPlacement.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabRebase.h>
#include <PrefabEditor/PrefabUnpack.h>
#include <World/Level.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "PrefabLayeredTestScene.h"

// 인스턴스 풀기 시험이다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.7절): 같은 객체·Entity가
// 남고 출처가 Default, 앵커가 relative에 구워지며 추적 항목·배치 기록이 빠진다. 되돌리기는 같은
// handle로 풀기 전 상태(저장 byte까지)를 되살리고 상태가 어긋나면 거부한다.
namespace rocks::prefab_placement_test::unpack_file {

using namespace layered_test;

namespace {

// 이 파일의 인스턴스 Guid다.
constexpr Guid UnpackFirst{0x554e504bull, 1};
constexpr Guid UnpackSecond{0x554e504bull, 2};
constexpr Guid UnpackNested{0x554e504bull, 3};
// 인스턴스 추가 Actor 노드의 NodeGuid다.
constexpr Guid UnpackAddedNode{0x554e504eull, 1};
// 중첩 frame 시험의 안쪽 prefab(SubobjectActor 하나)이다.
constexpr uint64 UnpackLeafId = 5781;
constexpr const char* UnpackLeafPath = "/Game/Prefabs/UnpackLeaf";
// 시험 score다.
constexpr int32 UnpackScore = 53;
constexpr int32 UnpackRevisedScore = 59;
// 다른 편집 World의 salt다.
constexpr uint64 UnpackReopenSalt = 71;
constexpr uint64 UnpackTryoutSalt = 72;
// 월드 행렬 비교 허용 오차다.
constexpr double UnpackTolerance = 1.0e-9;
// shear를 만드는 root 회전(rad)이다.
constexpr double UnpackShearRadians = 0.7;

// Pair(holder = root 있는 SubobjectActor, target = SaveActor)를 저작해 저장하고 저작 handle·
// NodeGuid를 둔다(다시 저장용).
struct UnpackPair {
    ObjectHandle holder;
    ObjectHandle target;
    Guid holderNode;
    Guid targetNode;
};

bool UnpackAuthorPair(SaveScene& save, UnpackPair& out) noexcept {
    if (!save.NewPrefab(PairId, PairPath)) {
        return false;
    }

    out.holder = save.Spawn<SubobjectActor>();
    out.target = save.Spawn<SaveActor>();
    const ObjectHandle roots[] = {out.holder, out.target};
    if (!save.Save(MakePrefabBodySaveInput(roots), PairId)) {
        return false;
    }

    World& world = *save.side.world;
    out.holderNode = EntityOf(world, out.holder);
    out.targetNode = EntityOf(world, out.target);
    return true;
}

ObjectHandle UnpackNodeOf(SaveScene& save, PrefabInstanceId id, const Guid& node) noexcept {
    auto found = FindPrefabNode(*save.side.prefabs, id, node);
    return found ? found.Value() : ObjectHandle{};
}

// 이 파일은 완전 풀기(PF7e1) 시험이다 — 중첩 인스턴스도 레벨 본문으로 푼다.
PrefabUnpackOptions UnpackCompletely() noexcept {
    PrefabUnpackOptions options;
    options.mode = PrefabUnpackMode::Completely;
    return options;
}

Result<void> UnpackOf(SaveScene& save, PrefabInstanceId id, PrefabUnpackResult& out,
                      AssetDiagnostic* failure = nullptr) noexcept {
    return UnpackPrefabInstance(*save.side.placements, {}, id, out, failure, UnpackCompletely());
}

Result<void> RestoreOf(SaveScene& save, PrefabUnpackState& state, PrefabUnpackRestoreResult& out,
                       AssetDiagnostic* failure = nullptr) noexcept {
    return RestorePrefabUnpack(*save.side.sync, {}, state, out, failure);
}

ErrorCode UnpackErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

Mat4d UnpackMatrixOf(World& world, ObjectHandle scene) noexcept {
    auto matrix = world.With<SceneComponent>(
        scene, [](SceneComponent& value) noexcept { return value.WorldMatrix(); });
    CHECK(matrix);
    return matrix ? matrix.Value() : Mat4d();
}

bool UnpackSameMatrix(const Mat4d& left, const Mat4d& right) noexcept {
    for (usize index = 0; index < 16; ++index) {
        if (fabs(left.m[index] - right.m[index]) > UnpackTolerance) {
            printf("  matrix[%zu] %.12g, expected %.12g\n", index, left.m[index], right.m[index]);
            return false;
        }
    }

    return true;
}

bool UnpackSameBits(const Transform& left, const Transform& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

Transform UnpackRelativeOf(World& world, ObjectHandle scene) noexcept {
    auto relative = world.With<SceneComponent>(
        scene, [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
    CHECK(relative);
    return relative ? relative.Value() : Transform::Identity();
}

bool UnpackSetRelative(World& world, ObjectHandle scene, const Transform& relative) noexcept {
    return world
        .With<SceneComponent>(
            scene,
            [&](SceneComponent& value) noexcept { return value.SetRelativeTransform(relative); })
        .IsOk();
}

ObjectOrigin UnpackOriginOf(World& world, ObjectHandle object) noexcept {
    auto origin = world.Objects().GetOrigin(world.Access(), object);
    CHECK(origin);
    return origin ? origin.Value() : ObjectOrigin::Runtime;
}

// actors 부분 트리의 handle이다(Actor 순).
bool UnpackSubtree(World& world, Span<const ObjectHandle> actors,
                   Array<ObjectHandle>& out) noexcept {
    out.Clear();
    for (const ObjectHandle actor : actors) {
        if (!world.CollectSubtree(actor, out)) {
            return false;
        }
    }

    return true;
}

// level 배치 원소 가운데 instanceGuid가 instance인 것이 있는가.
bool UnpackHasPlacement(World& world, ObjectHandle level, const Guid& instance) noexcept {
    auto found = world.With<Level>(level, [&](Level& value) noexcept {
        for (const InstancedStruct<>& element : value.Placements()) {
            const PrefabPlacement* placement = element.Get<PrefabPlacement>();
            if (placement != nullptr && placement->instanceGuid == instance) {
                return true;
            }
        }

        return false;
    });
    CHECK(found);
    return found && found.Value();
}

// 저장한 레벨 본문 byte다.
bool UnpackSavedBody(SaveScene& save, Array<uint8>& out) noexcept {
    return save.side.Save().IsOk() && save.scene.Body(out);
}

bool UnpackSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

// Outer(본문 SubobjectActor + 회전한 경로의 중첩 Leaf)를 저작하고 저작 Actor·중첩을 치운다. 놓은
// 인스턴스의 중첩 Leaf root는 경로 frame 앵커를 가진다.
struct UnpackOuter {
    Guid body;
    Guid leaf;
};

bool UnpackAuthorOuter(SaveScene& save, UnpackOuter& out) noexcept {
    if (!save.NewPrefab(UnpackLeafId, UnpackLeafPath)) {
        return false;
    }

    World& world = *save.side.world;
    const ObjectHandle leaf = save.Spawn<SubobjectActor>();
    const ObjectHandle leafRoots[] = {leaf};
    if (!save.Save(MakePrefabBodySaveInput(leafRoots), UnpackLeafId)) {
        return false;
    }

    auto nested =
        save.Place(UnpackNested, UnpackLeafId, Yawed(NestedYawRadians, At(FirstX, 0.0, 0.0)));
    const ObjectHandle body = save.Spawn<SubobjectActor>();
    if (!nested || body.IsNull()) {
        return false;
    }

    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle bodyRoots[] = {body};
    if (!save.Save(save.Input(ids, bodyRoots), OuterId)) {
        return false;
    }

    out.body = EntityOf(world, body);
    out.leaf = EntityOf(world, leaf);
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(nested.Value());
    if (record == nullptr) {
        return false;
    }

    Array<ObjectHandle> doomed(save.scene.env.allocator);
    if (!doomed.TryAppend(record->actors.View()) || !doomed.TryPushBack(body) ||
        !doomed.TryPushBack(leaf)) {
        return false;
    }

    for (const ObjectHandle actor : doomed) {
        if (!world.DestroyActor(actor)) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

// Pair를 놓은 장면이다(선택적으로 target score override).
struct UnpackScene {
    explicit UnpackScene(const char* name) noexcept : save(name) {
    }

    bool Build(const Transform& at = Yawed(NestedYawRadians, At(FirstX, SecondY, 0.0)),
               bool scored = true) noexcept {
        if (!save.ready || !UnpackAuthorPair(save, pair)) {
            return false;
        }

        auto placed = save.Place(UnpackFirst, PairId, at);
        if (!placed) {
            return false;
        }

        id = placed.Value();
        holder = UnpackNodeOf(save, id, pair.holderNode);
        target = UnpackNodeOf(save, id, pair.targetNode);
        return !holder.IsNull() && !target.IsNull() &&
               (!scored || SetScore(*save.side.world, target, UnpackScore));
    }

    World& Edit() noexcept {
        return *save.side.world;
    }

    PrefabWorld& Prefabs() noexcept {
        return *save.side.prefabs;
    }

    SaveScene save;
    UnpackPair pair;
    PrefabInstanceId id;
    ObjectHandle holder;
    ObjectHandle target;
};

} // namespace

// handle·이름·entityGuid·World Entity ID·Level이 그대로이고 추적 항목이 사라진다(id 낡음, Actor
// 소속 없음). 같은 원형의 다른 인스턴스는 그대로다.
TEST(PrefabUnpack_KeepsIdentity) {
    UnpackScene scene("prefab-unpack-identity");
    REQUIRE(scene.Build());
    World& world = scene.Edit();
    PrefabWorld& prefabs = scene.Prefabs();
    auto other = scene.save.Place(UnpackSecond, PairId, At(0.0, -SecondY, 0.0));
    REQUIRE(other);
    const Guid holderEntity = EntityOf(world, scene.holder);
    String holderName(scene.save.scene.env.allocator);
    REQUIRE(world.Objects().GetName(world.Access(), scene.holder, holderName));
    const ObjectHandle level = world.GetActorLevel(scene.holder).Value();
    CHECK(prefabs.LiveActors(FixedId(PairId)) == 4);

    PrefabUnpackResult result(scene.save.scene.env.allocator);
    REQUIRE(UnpackOf(scene.save, scene.id, result));
    CHECK(result.actors == 2);
    CHECK(result.droppedUnapplied == 0);
    CHECK(result.before.detached.record.Get() != nullptr);
    CHECK(prefabs.FindInstance(scene.id) == nullptr);
    CHECK(!prefabs.InstanceOf(scene.holder).IsValid());
    CHECK(prefabs.FindInstance(other.Value()) != nullptr);
    CHECK(prefabs.LiveActors(FixedId(PairId)) == 2);
    CHECK(EntityOf(world, scene.holder) == holderEntity);
    CHECK(world.FindActorByEntityId(holderEntity) == scene.holder);
    CHECK(world.GetActorLevel(scene.holder).Value() == level);
    CHECK(world.GetActorLedgerEntry(scene.holder) == 0);
    String nameAfter(scene.save.scene.env.allocator);
    REQUIRE(world.Objects().GetName(world.Access(), scene.holder, nameAfter));
    CHECK(nameAfter.View() == holderName.View());
    CHECK(ScoreOf(world, scene.target) == UnpackScore);
}

// PrefabNode·InstanceAdded 객체는 Default가 되고 ClassSubobject는 그대로다. 중첩 인스턴스 노드와
// 인스턴스 추가 Actor도 바뀐다.
TEST(PrefabUnpack_OriginsBecomeDefault) {
    SaveScene save("prefab-unpack-origins");
    REQUIRE(save.ready);
    UnpackOuter outer;
    REQUIRE(UnpackAuthorOuter(save, outer));
    PrefabOverrideSet set(save.scene.env.allocator);
    {
        PrefabNodeAddress address(set.addresses.GetAllocator());
        address.node = UnpackAddedNode;
        PrefabAddedNode added(set.added.GetAllocator());
        added.kind = PrefabAddedNodeKind::Object;
        added.type = GeneratedType<SubobjectActor>::Id();
        REQUIRE(set.addresses.TryPushBack(Move(address)));
        REQUIRE(set.added.TryPushBack(Move(added)));
    }

    auto placed = save.Place(UnpackFirst, OuterId, At(0.0, SecondY, 0.0), &set);
    auto other = save.Place(UnpackSecond, OuterId, At(0.0, -SecondY, 0.0));
    REQUIRE(placed && other);
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    const Guid path[] = {UnpackNested};
    auto nested = FindPrefabNode(prefabs, placed.Value(), path, outer.leaf);
    auto otherNested = FindPrefabNode(prefabs, other.Value(), path, outer.leaf);
    auto added = FindPrefabNode(prefabs, placed.Value(), UnpackAddedNode);
    REQUIRE(nested && otherNested && added);
    CHECK(UnpackOriginOf(world, nested.Value()) == ObjectOrigin::PrefabNode);
    CHECK(UnpackOriginOf(world, added.Value()) == ObjectOrigin::InstanceAdded);
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    Array<ObjectHandle> actors(save.scene.env.allocator);
    REQUIRE(actors.TryAppend(record->actors.View()));
    Array<ObjectHandle> subtree(save.scene.env.allocator);
    REQUIRE(UnpackSubtree(world, actors.View(), subtree));
    Array<ObjectOrigin> before(save.scene.env.allocator);
    uint32 changing = 0;
    uint32 subobjects = 0;
    for (const ObjectHandle object : subtree) {
        const ObjectOrigin origin = UnpackOriginOf(world, object);
        REQUIRE(before.TryPushBack(origin));
        changing +=
            origin == ObjectOrigin::PrefabNode || origin == ObjectOrigin::InstanceAdded ? 1 : 0;
        subobjects += origin == ObjectOrigin::ClassSubobject ? 1 : 0;
    }

    CHECK(subobjects > 0);
    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 UnpackCompletely()));
    CHECK(result.actors == 3);
    CHECK(result.objects == changing);
    CHECK(result.before.origins.Size() == changing);
    CHECK(result.before.subtree.Size() == subtree.Size());
    for (usize index = 0; index < subtree.Size(); ++index) {
        const ObjectOrigin now = UnpackOriginOf(world, subtree[index]);
        if (before[index] == ObjectOrigin::PrefabNode ||
            before[index] == ObjectOrigin::InstanceAdded) {
            CHECK(now == ObjectOrigin::Default);
        } else {
            CHECK(now == before[index]);
        }
    }

    CHECK(UnpackOriginOf(world, nested.Value()) == ObjectOrigin::Default);
    CHECK(UnpackOriginOf(world, added.Value()) == ObjectOrigin::Default);
    // 다른 인스턴스는 그대로다.
    CHECK(UnpackOriginOf(world, otherNested.Value()) == ObjectOrigin::PrefabNode);
}

// 인스턴스 Actor의 앵커(중첩 경로 frame root 포함)를 relative에 구워 월드 행렬이 그대로이고 앵커가
// 없다.
TEST(PrefabUnpack_BakesAnchors) {
    SaveScene save("prefab-unpack-anchors");
    REQUIRE(save.ready);
    UnpackOuter outer;
    REQUIRE(UnpackAuthorOuter(save, outer));
    auto placed = save.Place(UnpackFirst, OuterId, Yawed(NestedYawRadians, At(0.0, SecondY, 0.0)));
    REQUIRE(placed);
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    Array<ObjectHandle> actors(save.scene.env.allocator);
    REQUIRE(actors.TryAppend(record->actors.View()));
    Array<ObjectHandle> subtree(save.scene.env.allocator);
    REQUIRE(UnpackSubtree(world, actors.View(), subtree));
    Array<ObjectHandle> anchored(save.scene.env.allocator);
    Array<Mat4d> matrices(save.scene.env.allocator);
    uint32 framed = 0;
    for (const ObjectHandle object : subtree) {
        if (!world.GetComponentAnchor(object)) {
            continue;
        }

        auto frame = world.GetComponentAnchorFrame(object);
        REQUIRE(frame);
        framed += frame.Value().identity ? 0 : 1;
        REQUIRE(anchored.TryPushBack(object));
        REQUIRE(matrices.TryPushBack(UnpackMatrixOf(world, object)));
    }

    REQUIRE(anchored.Size() == actors.Size());
    CHECK(framed == 1);
    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 UnpackCompletely()));
    REQUIRE(result.bakedAnchors == anchored.Size());
    for (usize index = 0; index < anchored.Size(); ++index) {
        CHECK(world.GetComponentAnchor(anchored[index]).Error() == ErrorCode::NotFound);
        CHECK(world.GetComponentAnchorFrame(anchored[index]).Error() == ErrorCode::NotFound);
        CHECK(UnpackSameMatrix(UnpackMatrixOf(world, anchored[index]), matrices[index]));
        CHECK(UnpackSameBits(UnpackRelativeOf(world, anchored[index]),
                             result.before.anchors[index].baked));
    }
}

// 굽지 못하는 root(비균일 scale 배치 아래 회전한 root — shear)면
// Unsupported·PrefabTransformShear이고 아무것도 바뀌지 않는다.
TEST(PrefabUnpack_ShearRejects) {
    UnpackScene scene("prefab-unpack-shear");
    Transform stretched = At(FirstX, 0.0, 0.0);
    stretched.scale = Vec3d(2.0, 1.0, 1.0);
    REQUIRE(scene.Build(stretched));
    World& world = scene.Edit();
    PrefabWorld& prefabs = scene.Prefabs();
    const ObjectHandle root = RootOf(world, scene.holder);
    Transform tilted = UnpackRelativeOf(world, root);
    tilted.rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), UnpackShearRadians).Value();
    REQUIRE(UnpackSetRelative(world, root, tilted));
    const Mat4d before = UnpackMatrixOf(world, root);

    PrefabUnpackResult result(scene.save.scene.env.allocator);
    AssetDiagnostic failure;
    CHECK(UnpackErrorOf(UnpackOf(scene.save, scene.id, result, &failure)) ==
          ErrorCode::Unsupported);
    CHECK(failure.error == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabTransformShear);
    CHECK(result.before.detached.record.Get() == nullptr);
    CHECK(result.before.origins.IsEmpty() && result.before.anchors.IsEmpty());
    CHECK(prefabs.FindInstance(scene.id) != nullptr);
    CHECK(prefabs.InstanceOf(scene.holder) == scene.id);
    CHECK(world.GetComponentAnchor(root));
    CHECK(UnpackSameBits(UnpackRelativeOf(world, root), tilted));
    CHECK(UnpackSameMatrix(UnpackMatrixOf(world, root), before));
    CHECK(UnpackOriginOf(world, scene.holder) == ObjectOrigin::PrefabNode);
}

// 저장 뒤 배치 원소가 없고 Actor가 본문에 있다. 다른 편집 World에서 다시 읽으면 Entity·값·월드
// 위치가 같고 추적 인스턴스가 없다.
TEST(PrefabUnpack_LevelSaveRoundTrip) {
    UnpackScene scene("prefab-unpack-save");
    REQUIRE(scene.Build());
    World& world = scene.Edit();
    const Guid holderEntity = EntityOf(world, scene.holder);
    const Guid targetEntity = EntityOf(world, scene.target);
    const Mat4d holderMatrix = UnpackMatrixOf(world, RootOf(world, scene.holder));
    REQUIRE(scene.save.side.Save());
    CHECK(UnpackHasPlacement(world, scene.save.side.level, UnpackFirst));

    PrefabUnpackResult result(scene.save.scene.env.allocator);
    REQUIRE(UnpackOf(scene.save, scene.id, result));
    REQUIRE(scene.save.side.Save());
    CHECK(!UnpackHasPlacement(world, scene.save.side.level, UnpackFirst));

    EditorSide reopened(scene.save.scene);
    REQUIRE(reopened.Start(UnpackReopenSalt));
    REQUIRE(reopened.Open());
    World& other = *reopened.world;
    CHECK(reopened.prefabs->InstanceCount() == 0);
    const ObjectHandle holder = other.FindActorByEntityId(holderEntity);
    const ObjectHandle target = other.FindActorByEntityId(targetEntity);
    REQUIRE(!holder.IsNull() && !target.IsNull());
    CHECK(ScoreOf(other, target) == UnpackScore);
    CHECK(UnpackSameMatrix(UnpackMatrixOf(other, RootOf(other, holder)), holderMatrix));
    CHECK(UnpackOriginOf(other, holder) == ObjectOrigin::Default);
}

// 적용하지 못한 항목(원형에서 지운 노드의 값 — 고아)은 버리고 그 수를 결과에 담는다.
TEST(PrefabUnpack_DropsUnapplied) {
    UnpackScene scene("prefab-unpack-unapplied");
    REQUIRE(scene.Build(Transform{}));
    const ObjectHandle roots[] = {scene.pair.holder};
    REQUIRE(scene.save.Save(MakePrefabBodySaveInput(roots), PairId));
    PrefabRebaseResult rebased(scene.save.scene.env.allocator);
    REQUIRE(RebasePrefabInstance(*scene.save.side.sync, {}, scene.id, {}, rebased));
    REQUIRE(rebased.rebased);
    const PrefabInstanceRecord* record = scene.Prefabs().FindInstance(rebased.current);
    REQUIRE(record != nullptr);
    REQUIRE(record->unapplied.Size() == 1);

    PrefabUnpackResult result(scene.save.scene.env.allocator);
    REQUIRE(UnpackOf(scene.save, rebased.current, result));
    CHECK(result.droppedUnapplied == 1);
    REQUIRE(result.before.detached.record.Get() != nullptr);
    CHECK(result.before.detached.record->unapplied.Size() == 1);
}

// 되돌리면 같은 handle로 항목·앵커·출처·목록·계수가 돌아오고 레벨 저장 byte가 풀기 전과 같다.
// 다시 풀기(redo) 뒤 저장 byte는 첫 풀기와 같다.
TEST(PrefabUnpack_RestoreRoundTrip) {
    UnpackScene scene("prefab-unpack-restore");
    REQUIRE(scene.Build());
    World& world = scene.Edit();
    PrefabWorld& prefabs = scene.Prefabs();
    const ObjectHandle root = RootOf(world, scene.holder);
    auto anchor = world.GetComponentAnchor(root);
    REQUIRE(anchor);
    const Transform relative = UnpackRelativeOf(world, root);
    const Mat4d matrix = UnpackMatrixOf(world, root);
    Array<uint8> packed(scene.save.scene.env.allocator);
    REQUIRE(UnpackSavedBody(scene.save, packed));

    PrefabUnpackResult result(scene.save.scene.env.allocator);
    REQUIRE(UnpackOf(scene.save, scene.id, result));
    Array<uint8> unpacked(scene.save.scene.env.allocator);
    REQUIRE(UnpackSavedBody(scene.save, unpacked));
    CHECK(!UnpackSameBytes(packed, unpacked));

    PrefabUnpackRestoreResult restored(scene.save.scene.env.allocator);
    REQUIRE(RestoreOf(scene.save, result.before, restored));
    CHECK(restored.restored.IsValid());
    CHECK(!restored.rebase.rebased);
    CHECK(restored.rebase.current == restored.restored);
    CHECK(result.before.detached.record.Get() == nullptr);
    CHECK(result.before.origins.IsEmpty() && result.before.anchors.IsEmpty());
    CHECK(prefabs.InstanceOf(scene.holder) == restored.restored);
    CHECK(prefabs.LiveActors(FixedId(PairId)) == 2);
    CHECK(UnpackNodeOf(scene.save, restored.restored, scene.pair.targetNode) == scene.target);
    auto back = world.GetComponentAnchor(root);
    REQUIRE(back);
    CHECK(UnpackSameBits(back.Value(), anchor.Value()));
    CHECK(UnpackSameBits(UnpackRelativeOf(world, root), relative));
    CHECK(UnpackSameMatrix(UnpackMatrixOf(world, root), matrix));
    CHECK(UnpackOriginOf(world, scene.holder) == ObjectOrigin::PrefabNode);
    Array<uint8> again(scene.save.scene.env.allocator);
    REQUIRE(UnpackSavedBody(scene.save, again));
    CHECK(UnpackSameBytes(packed, again));

    // redo.
    PrefabUnpackResult redo(scene.save.scene.env.allocator);
    REQUIRE(UnpackOf(scene.save, restored.restored, redo));
    Array<uint8> redone(scene.save.scene.env.allocator);
    REQUIRE(UnpackSavedBody(scene.save, redone));
    CHECK(UnpackSameBytes(unpacked, redone));
}

// 되돌릴 때의 상태가 풀었을 때와 다르면 InvalidArgument이고 아무것도 바뀌지 않는다: 구운 root가
// 움직임·앵커 있음, 출처가 Default 아님, 부분 트리에 Component 더함, 목록 끝이 다름, Actor 파괴.
// 어긋남을 되돌리면 되돌리기가 된다.
TEST(PrefabUnpack_RestoreRejectsDrift) {
    UnpackScene scene("prefab-unpack-drift");
    REQUIRE(scene.Build());
    World& world = scene.Edit();
    PrefabWorld& prefabs = scene.Prefabs();
    ObjectRegistry& objects = world.Objects();
    const ObjectHandle root = RootOf(world, scene.holder);
    PrefabUnpackResult result(scene.save.scene.env.allocator);
    REQUIRE(UnpackOf(scene.save, scene.id, result));
    PrefabUnpackState& state = result.before;
    REQUIRE(!state.anchors.IsEmpty());
    PrefabUnpackRestoreResult restored(scene.save.scene.env.allocator);
    auto refused = [&]() noexcept {
        AssetDiagnostic failure;
        const bool same = UnpackErrorOf(RestoreOf(scene.save, state, restored, &failure)) ==
                              ErrorCode::InvalidArgument &&
                          failure.error == ErrorCode::InvalidArgument &&
                          state.detached.record.Get() != nullptr &&
                          !prefabs.InstanceOf(scene.holder).IsValid() &&
                          world.GetActorLedgerEntry(scene.holder) == 0;
        return same;
    };

    // 구운 root가 움직였다.
    Transform moved = state.anchors[0].baked;
    moved.translation.z += 1.0;
    REQUIRE(UnpackSetRelative(world, root, moved));
    CHECK(refused());
    REQUIRE(UnpackSetRelative(world, root, state.anchors[0].baked));

    // 앵커가 다시 있다.
    REQUIRE(world.SetComponentAnchor(root, Transform::Identity()));
    CHECK(refused());
    REQUIRE(world.ClearComponentAnchor(root));

    // 출처가 Default가 아니다.
    REQUIRE(objects.SetOrigin(world.Access(), scene.holder, ObjectOrigin::PrefabNode));
    CHECK(refused());
    REQUIRE(objects.SetOrigin(world.Access(), scene.holder, ObjectOrigin::Default));

    // 부분 트리에 Component를 더했다.
    auto part = world.AddComponent<SaveComponent>(scene.holder);
    REQUIRE(part);
    CHECK(refused());
    REQUIRE(world.DestroyComponent(part.Value()));
    REQUIRE(world.Settle());

    // 풀린 Actor 뒤에 다른 Actor가 생겼다(목록 끝이 다름).
    const ObjectHandle late = scene.save.Spawn<SaveActor>();
    REQUIRE(!late.IsNull());
    CHECK(refused());
    REQUIRE(world.DestroyActor(late));
    REQUIRE(world.Settle());

    REQUIRE(RestoreOf(scene.save, state, restored));
    CHECK(prefabs.InstanceOf(scene.holder) == restored.restored);

    // Actor 파괴: 다시 풀고 target을 지우면 되돌릴 수 없다.
    PrefabUnpackResult again(scene.save.scene.env.allocator);
    REQUIRE(UnpackOf(scene.save, restored.restored, again));
    REQUIRE(world.DestroyActor(scene.target));
    REQUIRE(world.Settle());
    AssetDiagnostic failure;
    CHECK(UnpackErrorOf(RestoreOf(scene.save, again.before, restored, &failure)) ==
          ErrorCode::InvalidArgument);
    CHECK(again.before.detached.record.Get() != nullptr);
}

// 앵커 되쓰기 실패(변경 통지 관찰자가 다음 Component에 앵커를 거는 계약 위반): 되돌리기는 그
// 오류이고 항목을 다시 떼고 출처를 Default로 돌리고 되쓴 앵커를 다시 굽는다(state는 다시 뗀 항목).
// 원인을 치우면 되돌리기가 된다.
TEST(PrefabUnpack_RestoreRollsBackAnchorFailure) {
    SaveScene save("prefab-unpack-restore-rollback");
    REQUIRE(save.ready);
    UnpackOuter outer;
    REQUIRE(UnpackAuthorOuter(save, outer));
    auto placed = save.Place(UnpackFirst, OuterId, Yawed(NestedYawRadians, At(0.0, SecondY, 0.0)));
    REQUIRE(placed);
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 UnpackCompletely()));
    PrefabUnpackState& state = result.before;
    REQUIRE(state.anchors.Size() == 2);
    REQUIRE(!state.origins.IsEmpty());
    const ObjectHandle first = state.anchors[0].component;
    const ObjectHandle second = state.anchors[1].component;
    const Transform firstBaked = state.anchors[0].baked;
    const Mat4d firstMatrix = UnpackMatrixOf(world, first);
    const usize instances = prefabs.InstanceCount();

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

    PrefabUnpackRestoreResult restored(save.scene.env.allocator);
    AssetDiagnostic failure;
    CHECK(UnpackErrorOf(RestorePrefabUnpack(*save.side.sync, {}, state, restored, &failure)) ==
          ErrorCode::InvalidArgument);
    CHECK(intruded == ErrorCode::None);
    CHECK(failure.error == ErrorCode::InvalidArgument);
    CHECK(!restored.restored.IsValid());
    REQUIRE(state.detached.record.Get() != nullptr);
    CHECK(state.anchors.Size() == 2);
    CHECK(prefabs.InstanceCount() == instances);
    for (const PrefabUnpackOrigin& entry : state.origins) {
        CHECK(UnpackOriginOf(world, entry.object) == ObjectOrigin::Default);
        CHECK(!prefabs.InstanceOf(entry.object).IsValid());
    }

    CHECK(world.GetComponentAnchor(first).Error() == ErrorCode::NotFound);
    CHECK(UnpackSameBits(UnpackRelativeOf(world, first), firstBaked));
    CHECK(UnpackSameMatrix(UnpackMatrixOf(world, first), firstMatrix));
    // 관찰자가 건 앵커는 그대로다(그것을 치우면 되돌릴 수 있다).
    CHECK(world.GetComponentAnchor(second));
    CHECK(world.Objects().Unsubscribe(world.Access(), subscribed.Value()));
    REQUIRE(world.ClearComponentAnchor(second));
    REQUIRE(RestorePrefabUnpack(*save.side.sync, {}, state, restored));
    CHECK(restored.restored.IsValid());
    CHECK(prefabs.InstanceCount() == instances + 1);
    CHECK(world.GetComponentAnchor(first));
    CHECK(world.GetComponentAnchor(second));
}

// 풀어 둔 동안 원형을 다시 저장하면 되돌리기가 같은 인스턴스 전파를 이어 새 원형 값이다.
TEST(PrefabUnpack_RestoreRebases) {
    UnpackScene scene("prefab-unpack-rebase");
    REQUIRE(scene.Build(Transform{}, false));
    World& world = scene.Edit();
    PrefabUnpackResult result(scene.save.scene.env.allocator);
    REQUIRE(UnpackOf(scene.save, scene.id, result));
    REQUIRE(SetScore(world, scene.pair.target, UnpackRevisedScore));
    const ObjectHandle roots[] = {scene.pair.holder, scene.pair.target};
    REQUIRE(scene.save.Save(MakePrefabBodySaveInput(roots), PairId));

    PrefabUnpackRestoreResult restored(scene.save.scene.env.allocator);
    REQUIRE(RestoreOf(scene.save, result.before, restored));
    CHECK(restored.restored.IsValid());
    CHECK(restored.rebase.error == ErrorCode::None);
    CHECK(restored.rebase.rebased);
    REQUIRE(scene.Prefabs().FindInstance(restored.rebase.current) != nullptr);
    const ObjectHandle target =
        UnpackNodeOf(scene.save, restored.rebase.current, scene.pair.targetNode);
    REQUIRE(!target.IsNull());
    CHECK(ScoreOf(world, target) == UnpackRevisedScore);
}

// 거부: 무효 id Unsupported, null 세션·세션 원소 InvalidArgument, 낡은 id StaleHandle, 편집 World
// 아님 Unsupported, 빈 state 되돌리기 InvalidArgument — 모두 인스턴스는 그대로다.
TEST(PrefabUnpack_Rejects) {
    UnpackScene scene("prefab-unpack-rejects");
    REQUIRE(scene.Build());
    PrefabWorld& prefabs = scene.Prefabs();
    PrefabUnpackResult result(scene.save.scene.env.allocator);
    CHECK(UnpackErrorOf(UnpackOf(scene.save, PrefabInstanceId{}, result)) ==
          ErrorCode::Unsupported);

    PrefabEditSession* const nulls[] = {nullptr};
    CHECK(UnpackErrorOf(UnpackPrefabInstance(*scene.save.side.placements, nulls, scene.id,
                                             result)) == ErrorCode::InvalidArgument);
    CHECK(prefabs.FindInstance(scene.id) != nullptr);

    // 세션 중첩 원소다(PF7e2 전).
    auto nested = scene.save.Place(UnpackNested, PairId, At(FirstX, 0.0, 0.0));
    REQUIRE(nested);
    const PrefabInstanceId nestedIds[] = {nested.Value()};
    REQUIRE(scene.save.Save(scene.save.Input(nestedIds), OuterId));
    OpenWorld open(scene.save);
    REQUIRE(open.ready);
    PrefabEditSession session(scene.save.scene.env.allocator);
    REQUIRE(open.Open(session));
    REQUIRE(session.Nested().Size() == 1);
    const PrefabInstanceId member = session.Nested()[0];
    PrefabEditSession* const sessions[] = {&session};
    CHECK(UnpackErrorOf(UnpackPrefabInstance(*open.side.placements, sessions, member, result)) ==
          ErrorCode::InvalidArgument);
    CHECK(open.side.prefabs->FindInstance(member) != nullptr);

    // 낡은 id.
    REQUIRE(UnpackOf(scene.save, scene.id, result));
    PrefabUnpackResult stale(scene.save.scene.env.allocator);
    CHECK(UnpackErrorOf(UnpackOf(scene.save, scene.id, stale)) == ErrorCode::StaleHandle);

    // 편집 World가 아니다.
    EditorSide tryout(scene.save.scene);
    REQUIRE(tryout.Start(UnpackTryoutSalt, true, WorldKind::Tryout));
    CHECK(UnpackErrorOf(UnpackPrefabInstance(*tryout.placements, {}, PrefabInstanceId{1, 0},
                                             stale)) == ErrorCode::Unsupported);
    PrefabUnpackRestoreResult restored(scene.save.scene.env.allocator);
    CHECK(UnpackErrorOf(RestorePrefabUnpack(*tryout.sync, {}, result.before, restored)) ==
          ErrorCode::Unsupported);
    CHECK(result.before.detached.record.Get() != nullptr);

    // 빈 state.
    PrefabUnpackState empty(scene.save.scene.env.allocator);
    CHECK(UnpackErrorOf(RestoreOf(scene.save, empty, restored)) == ErrorCode::InvalidArgument);
}

// 추가 중첩(층 원형) 인스턴스는 레벨 저장이 배치째 쓰고(Docs/Design/Prefab/29-Pf8Cook.ko.md
// 16.37.3절 B9 1), 풀면 본문 객체가 되어 저장된다(층 Entity 그대로).
TEST(PrefabUnpack_LayeredInstance) {
    SaveScene save("prefab-unpack-layered");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    auto placed = PlaceLayered(save, UnpackFirst, PairId);
    REQUIRE(placed);
    CHECK(save.side.Save());
    auto layered = LayerNodeOf(*save.side.prefabs, placed.Value(), nodes.extra);
    REQUIRE(layered);
    const Guid layeredEntity = EntityOf(*save.side.world, layered.Value());

    PrefabUnpackResult result(save.scene.env.allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 UnpackCompletely()));
    CHECK(result.actors == 4);
    REQUIRE(save.side.Save());
    CHECK(save.side.prefabs->InstanceCount() == 0);

    EditorSide reopened(save.scene);
    REQUIRE(reopened.Start(UnpackReopenSalt));
    REQUIRE(reopened.Open());
    CHECK(!reopened.world->FindActorByEntityId(layeredEntity).IsNull());
}

// 부착 인스턴스: 부착 부모 기준 앵커를 굽고 부모는 그대로다. 부모가 본문 Actor면 풀린 뒤 저장되고,
// 다른 추적 인스턴스의 Component면 attachParent 자리가 행이 될 수 없어 그 인스턴스도 풀어야
// 저장된다.
TEST(PrefabUnpack_AttachedInstance) {
    UnpackScene scene("prefab-unpack-attached");
    REQUIRE(scene.Build(At(0.0, -SecondY, 0.0), false));
    World& world = scene.Edit();
    PrefabWorld& prefabs = scene.Prefabs();
    auto archetype = scene.save.Archetype(PairId);
    REQUIRE(archetype);
    auto spawnAttached = [&](Guid instance, ObjectHandle parent) noexcept {
        SpawnPrefabParams params;
        params.level = scene.save.side.level;
        params.instanceGuid = instance;
        params.tracked = true;
        params.attachParent = parent;
        params.transform = Yawed(NestedYawRadians, At(FirstX, 0.0, 0.0));
        auto spawned = SpawnPrefabArchetype(prefabs, archetype.Value().archetype, params);
        CHECK(spawned);
        return spawned ? spawned.Value().instance : PrefabInstanceId{};
    };

    // 부모가 본문 Actor root다.
    const ObjectHandle plain = scene.save.Spawn<SubobjectActor>();
    const ObjectHandle plainRoot = RootOf(world, plain);
    REQUIRE(!plainRoot.IsNull());
    const PrefabInstanceId onBody = spawnAttached(UnpackSecond, plainRoot);
    REQUIRE(onBody.IsValid());
    const ObjectHandle attachedHolder = UnpackNodeOf(scene.save, onBody, scene.pair.holderNode);
    const ObjectHandle attachedRoot = RootOf(world, attachedHolder);
    const Mat4d before = UnpackMatrixOf(world, attachedRoot);
    CHECK(!scene.save.side.Save());
    PrefabUnpackResult result(scene.save.scene.env.allocator);
    REQUIRE(UnpackOf(scene.save, onBody, result));
    REQUIRE(result.before.anchors.Size() == 1);
    CHECK(result.before.anchors[0].attachParent == plainRoot);
    CHECK(world.GetComponentAnchor(attachedRoot).Error() == ErrorCode::NotFound);
    CHECK(UnpackSameMatrix(UnpackMatrixOf(world, attachedRoot), before));
    auto parent = world.With<SceneComponent>(
        attachedRoot, [](SceneComponent& value) noexcept { return value.Parent(); });
    REQUIRE(parent);
    CHECK(parent.Value() == plainRoot);
    CHECK(scene.save.side.Save());

    // 부모가 다른 추적 인스턴스(scene.id)의 Component다.
    const PrefabInstanceId onInstance = spawnAttached(UnpackNested, RootOf(world, scene.holder));
    REQUIRE(onInstance.IsValid());
    PrefabUnpackResult inner(scene.save.scene.env.allocator);
    REQUIRE(UnpackOf(scene.save, onInstance, inner));
    CHECK(!scene.save.side.Save());
    PrefabUnpackResult outer(scene.save.scene.env.allocator);
    REQUIRE(UnpackOf(scene.save, scene.id, outer));
    CHECK(scene.save.side.Save());
}

} // namespace rocks::prefab_placement_test::unpack_file
