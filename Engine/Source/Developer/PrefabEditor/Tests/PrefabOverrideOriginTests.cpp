#include <Object/ConstructionContext.h>
#include <PrefabEditor/PrefabOverrideCollect.h>
#include <TestSupport/Test.h>
#include "PrefabOverrideTestScene.h"

// 수집이 생성 출처로 추가 노드를 고르는지다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.4절
// PF5b): Runtime 출처(BeginPlay 뒤 AddComponent·SpawnActor)는 저장 불가 클래스처럼 빠지고, 이
// 인스턴스 표에 없는 PrefabNode 출처(다른 인스턴스의 노드)가 추가 루트로 오거나 인스턴스 노드
// 아래에 있으면 InvalidArgument다.
namespace rocks::prefab_override_test::origin_file {

TEST(PrefabOverride_CollectChoosesByOrigin) {
    CollectScene scene(205);
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle roots[] = {holder};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> first(scene.allocator);
    auto spawned = scene.Spawn(archetype, first);
    REQUIRE(spawned);
    Array<ObjectHandle> second(scene.allocator);
    auto other = scene.Spawn(archetype, second);
    REQUIRE(other);
    Array<ObjectHandle> third(scene.allocator);
    auto stray = scene.Spawn(archetype, third);
    REQUIRE(stray);

    // 다른 인스턴스의 원형 루트를 추가 루트로 준다.
    PrefabCollectInput foreignRoot;
    foreignRoot.instanceGuid = spawned.Value().instanceGuid;
    foreignRoot.nodes = first.View();
    const ObjectHandle foreignRoots[] = {second[0]};
    foreignRoot.addedRoots = Span<const ObjectHandle>(foreignRoots, 1);
    PrefabOverrideSet rejected(scene.allocator);
    auto rootResult =
        CollectPrefabOverrides(*scene.prefabs, *archetype, foreignRoot, rejected, &scene.issues);
    CHECK(!rootResult && rootResult.Error() == ErrorCode::InvalidArgument);

    // 인스턴스 노드 아래 PrefabNode 출처 객체(옮겨 붙인 다른 인스턴스 노드와 같은 모양).
    ObjectRegistry& objects = scene.target->Objects();
    RootRef<Object> strayRoot[1];
    ObjectHandle strayNote;
    {
        ConstructionContext transaction(objects, scene.target->Access());
        REQUIRE(transaction.SetCreationOrigin(ObjectOrigin::PrefabNode));
        auto made = transaction.Create<Object>(
            GeneratedType<world_fixture::PrefabOverrideNote>::Id(), third[0], "Stray");
        REQUIRE(made);
        strayNote = made.Value();
        REQUIRE(transaction.Commit(Span<const ObjectHandle>(&strayNote, 1),
                                   Span<RootRef<Object>>(strayRoot, 1)));
    }

    PrefabOverrideSet underInstance(scene.allocator);
    auto innerResult = scene.Collect(*archetype, stray.Value(), third.View(), underInstance);
    CHECK(!innerResult && innerResult.Error() == ErrorCode::InvalidArgument);

    // 게임 실행 중 만든 component·Actor는 Runtime이라 추가 노드가 아니다.
    REQUIRE(scene.target->BeginPlay());
    auto runtimePart = scene.target->AddComponent<world_fixture::PrefabEventComponent>(first[0]);
    REQUIRE(runtimePart);
    const ObjectHandle runtimeActor = scene.Outside<world_fixture::PrefabOverrideActor>();
    auto origin = objects.GetOrigin(scene.target->Access(), runtimePart.Value());
    REQUIRE(origin);
    CHECK(origin.Value() == ObjectOrigin::Runtime);
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = first.View();
    input.addedRoots = Span<const ObjectHandle>(&runtimeActor, 1);
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues));
    ExpectEmpty(set, *archetype);
    CHECK(scene.issues.IsEmpty());
}

} // namespace rocks::prefab_override_test::origin_file
