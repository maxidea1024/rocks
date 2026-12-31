#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabInstance.h>
#include <World/SceneComponent.h>

#include "PrefabExpandTestScene.h"

// 중첩 노드 주소 시험이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.27절 PF6d1): 같은 잎을
// 두 번 중첩한 원형의 추적 spawn — 두 사본은 경로로 갈리는 주소 Entity를 받고 주소 조회가 각
// 사본을 찾는다. 공용 장면은 PrefabExpandTestScene.h다.
using namespace rocks;
using world_fixture::SaveActor;

namespace prefab_nesting_address_tests_file {

using namespace rocks::prefab_expand_test_support;

// 경로 path 아래 노드 node의 주소다.
PrefabNodeAddress AddressAt(Allocator& allocator, Span<const Guid> path, Guid node) noexcept {
    PrefabNodeAddress address(allocator);
    address.node = node;
    CHECK(address.instancePath.TryAppend(path));
    return address;
}

// 같은 잎(Inner — Actor 하나)을 N1·N2로 두 번 중첩한 Outer를 추적 spawn한다. 두 잎 Actor의
// Entity는 Derive(I, NodeEntity(k))이고 서로 다르다. 주소 조회 [N1]·[N2]는 각 사본, 빈 경로 Guid
// 판은 본문 Actor만 찾고 잎 NodeGuid는 NotFound다(빈 경로에 없다). 원형에 없는 경로도 NotFound다.
TEST(PrefabNesting_SamePrefabTwiceHasDistinctAddresses) {
    ExpandScene scene(19);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle body = scene.Scored(OuterScore);
    const Guid bodyNode = scene.NodeOf(body);
    const ObjectHandle bodyRoots[] = {body};

    auto outerInput = scene.PlainInput(bodyRoots, OuterAsset);
    REQUIRE(outerInput->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)));
    REQUIRE(outerInput->nested.TryPushBack(scene.Nested(NestedSecond, InnerAsset)));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 3);

    const Guid firstStep[] = {NestedFirst};
    const Guid secondStep[] = {NestedSecond};
    auto first = root.FindNode(Span<const Guid>(firstStep, 1), leafNode);
    auto second = root.FindNode(Span<const Guid>(secondStep, 1), leafNode);
    auto top = root.FindNode(bodyNode);
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(top);
    CHECK(first.Value() != second.Value());
    CHECK(root.NodeEntity(first.Value()) != root.NodeEntity(second.Value()));

    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.tracked = true;
    ObjectHandle spawned[3];
    auto made =
        SpawnPrefabArchetype(*scene.prefabs, out.root, params, Span<ObjectHandle>(spawned, 3));
    REQUIRE(made);
    const PrefabSpawnResult& result = made.Value();
    REQUIRE(result.instance.IsValid());
    const ObjectHandle firstActor = spawned[first.Value()];
    const ObjectHandle secondActor = spawned[second.Value()];
    CHECK(scene.target->GetEntityId(firstActor) ==
          DerivePrefabEntityId(result.instanceGuid, root.NodeEntity(first.Value())));
    CHECK(scene.target->GetEntityId(secondActor) ==
          DerivePrefabEntityId(result.instanceGuid, root.NodeEntity(second.Value())));
    CHECK(scene.target->GetEntityId(firstActor) != scene.target->GetEntityId(secondActor));

    const PrefabWorld& prefabs = *scene.prefabs;
    auto firstFound =
        FindPrefabNode(prefabs, result.instance, AddressAt(scene.allocator, firstStep, leafNode));
    auto secondFound =
        FindPrefabNode(prefabs, result.instance, AddressAt(scene.allocator, secondStep, leafNode));
    REQUIRE(firstFound);
    REQUIRE(secondFound);
    CHECK(firstFound.Value() == firstActor);
    CHECK(secondFound.Value() == secondActor);

    // 빈 경로: 본문 Actor는 Guid 판·빈 주소 판 모두 찾고, 잎 NodeGuid는 NotFound다.
    auto bodyFound = FindPrefabNode(prefabs, result.instance, bodyNode);
    REQUIRE(bodyFound);
    CHECK(bodyFound.Value() == spawned[top.Value()]);
    auto bodyAddress =
        FindPrefabNode(prefabs, result.instance, AddressAt(scene.allocator, {}, bodyNode));
    REQUIRE(bodyAddress);
    CHECK(bodyAddress.Value() == spawned[top.Value()]);
    auto leafByGuid = FindPrefabNode(prefabs, result.instance, leafNode);
    REQUIRE(!leafByGuid);
    CHECK(leafByGuid.Error() == ErrorCode::NotFound);

    // 원형에 없는 경로·경로 아래 없는 NodeGuid는 NotFound다.
    const Guid missingStep[] = {NestedInner};
    auto missingPath =
        FindPrefabNode(prefabs, result.instance, AddressAt(scene.allocator, missingStep, leafNode));
    REQUIRE(!missingPath);
    CHECK(missingPath.Error() == ErrorCode::NotFound);
    auto missingNode =
        FindPrefabNode(prefabs, result.instance, AddressAt(scene.allocator, firstStep, bodyNode));
    REQUIRE(!missingNode);
    CHECK(missingNode.Error() == ErrorCode::NotFound);
}

// 행렬 a와 b의 원소가 모두 tolerance 안인지다.
bool NearMatrix(const Mat4d& a, const Mat4d& b) noexcept {
    constexpr double Tolerance = 1.0e-9;
    for (usize index = 0; index < 16; ++index) {
        const double delta = a.m[index] - b.m[index];
        if (delta > Tolerance || delta < -Tolerance) {
            return false;
        }
    }

    return true;
}

Mat4d RootMatrixOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    CHECK(root);
    if (!root) {
        return Mat4d();
    }

    auto matrix = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& value) noexcept { return value.WorldMatrix(); });
    CHECK(matrix);
    return matrix ? matrix.Value() : Mat4d();
}

// 두 단 중첩(Outer [N] (100, 0, 0)·scale 2 → Mid [M] yaw 30·(10, 0, 0) → Inner 잎 relative
// (5, 0, 0))의 앵커·구움(15.27절 PF6d2). frame = M(t_M) × M(t_N)이다. 추적 spawn은 인스턴스가
// 비균일 scale이어도(회전한 중첩 아래 — 합성은 shear) 성공하고 잎 root 월드 행렬 = 상대 × frame ×
// 인스턴스, 앵커는 인스턴스 transform 그대로이며 옮기기 뒤도 같은 식이다. 추적 않는 spawn은
// relative에 굽고, 비균일 인스턴스로 구우면 shear라 Unsupported·PrefabTransformShear다.
TEST(PrefabNesting_AnchorsComposeNestedTransform) {
    ExpandScene scene(20);
    REQUIRE(scene.Ready());
    // root component가 있는 잎이다.
    const ObjectHandle leaf = scene.Author<SubobjectActor>();
    Transform relative;
    relative.translation = Vec3d(5.0, 0.0, 0.0);
    auto leafRoot = scene.source->With<Actor>(
        leaf, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(leafRoot);
    REQUIRE(
        scene.source->With<SceneComponent>(leafRoot.Value(), [&](SceneComponent& value) noexcept {
            return value.SetRelativeTransform(relative);
        }));
    const ObjectHandle innerRoots[] = {leaf};

    Transform midStep;
    midStep.rotation = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5235987755982988).Value();
    midStep.translation = Vec3d(10.0, 0.0, 0.0);
    Transform outerStep;
    outerStep.translation = Vec3d(100.0, 0.0, 0.0);
    outerStep.scale = Vec3d(2.0, 2.0, 2.0);
    auto midInput = scene.Composite(MidAsset, 6);
    PrefabPlacement inner = scene.Nested(NestedInner, InnerAsset);
    inner.transform = midStep;
    REQUIRE(midInput->nested.TryPushBack(Move(inner)));
    auto outerInput = scene.Composite(OuterAsset, 5);
    PrefabPlacement mid = scene.Nested(NestedFirst, MidAsset);
    mid.transform = outerStep;
    REQUIRE(outerInput->nested.TryPushBack(Move(mid)));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(Move(midInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    // 잎 Actor와 선언 하위 객체 노드가 함께 있다 — Actor 노드는 주소로 찾는다.
    constexpr usize NodeSlots = 8;
    const usize nodeCount = out.root->NodeCount();
    REQUIRE(nodeCount <= NodeSlots);
    const Guid leafPath[] = {NestedFirst, NestedInner};
    auto actorNode = out.root->FindNode(leafPath, scene.NodeOf(leaf));
    REQUIRE(actorNode);
    const usize actorIndex = actorNode.Value();
    const Transform chain[] = {midStep, outerStep};
    auto frame = MakeComponentAnchorFrame(chain);
    REQUIRE(frame);

    // 추적 spawn: 비균일 인스턴스도 성공, 월드 행렬 = 상대 × frame × 인스턴스.
    Transform instance;
    instance.translation = Vec3d(0.0, 0.0, 50.0);
    instance.scale = Vec3d(1.0, 3.0, 1.0);
    SpawnPrefabParams tracked;
    tracked.level = scene.target->PersistentLevel();
    tracked.tracked = true;
    tracked.transform = instance;
    ObjectHandle anchored[NodeSlots];
    auto made = SpawnPrefabArchetype(*scene.prefabs, out.root, tracked,
                                     Span<ObjectHandle>(anchored, nodeCount));
    REQUIRE(made);
    CHECK(NearMatrix(RootMatrixOf(*scene.target, anchored[actorIndex]),
                     relative.ToMatrix() * frame.Value().matrix * instance.ToMatrix()));
    auto root = scene.target->With<Actor>(
        anchored[actorIndex], [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    auto anchor = scene.target->GetComponentAnchor(root.Value());
    REQUIRE(anchor);
    CHECK(anchor.Value().translation == instance.translation);
    CHECK(anchor.Value().scale == instance.scale);
    auto relativeAfter = scene.target->With<SceneComponent>(
        root.Value(), [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
    REQUIRE(relativeAfter);
    CHECK(relativeAfter.Value().translation == relative.translation);

    // 옮기기: 같은 식으로 따라온다.
    Transform moved = instance;
    moved.translation = Vec3d(30.0, 0.0, 50.0);
    REQUIRE(SetPrefabInstanceTransform(*scene.prefabs, made.Value().instance, moved));
    CHECK(NearMatrix(RootMatrixOf(*scene.target, anchored[actorIndex]),
                     relative.ToMatrix() * frame.Value().matrix * moved.ToMatrix()));

    // 추적 않는 spawn(균일 인스턴스): relative = TryFromMatrix(상대 × frame × 인스턴스).
    Transform uniform;
    uniform.translation = Vec3d(0.0, 0.0, 50.0);
    SpawnPrefabParams baked;
    baked.level = scene.target->PersistentLevel();
    baked.transform = uniform;
    ObjectHandle plain[NodeSlots];
    REQUIRE(SpawnPrefabArchetype(*scene.prefabs, out.root, baked,
                                 Span<ObjectHandle>(plain, nodeCount)));
    CHECK(NearMatrix(RootMatrixOf(*scene.target, plain[actorIndex]),
                     relative.ToMatrix() * frame.Value().matrix * uniform.ToMatrix()));

    // 추적 않는 spawn(비균일 인스턴스): 구움이 shear라 Unsupported·PrefabTransformShear.
    const usize before = scene.SpawnedCount();
    baked.transform = instance;
    ObjectHandle sheared[NodeSlots];
    AssetDiagnostic shear;
    auto rejected = SpawnPrefabArchetype(*scene.prefabs, out.root, baked,
                                         Span<ObjectHandle>(sheared, nodeCount), nullptr, &shear);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::Unsupported);
    CHECK(shear.code == AssetDiagnosticCode::PrefabTransformShear);
    CHECK(scene.SpawnedCount() == before);
}

} // namespace prefab_nesting_address_tests_file
