#include <Prefab/PrefabInstance.h>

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

} // namespace prefab_nesting_address_tests_file
