#include "NetPrefabCompanionTestSupport.h"
#include "NetWorldReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>

// 아직 등록하지 않은 객체가 앞으로 등록될지의 판정이다(NetWorldReplication::PendingRootOf,
// Docs/Design/GameNetworking 8.11절의 "쥐기"). 틀리면 RPC를 잃거나 오래 쥔다.
namespace rocks::net::test::net_world_rpc_pending_tests_file {

using world_fixture::RpcActor;
using world_fixture::RpcComponent;
using world_fixture::RpcItem;

namespace {

RootRef<Object> NewItem(ServerWorld& server, TypeId type, ObjectHandle outer) noexcept {
    auto made =
        server.world->Objects().NewObject<Object>(server.world->Access(), type, outer, "Pouch");
    CHECK(made);
    return made ? Move(made.Value()) : RootRef<Object>();
}

} // namespace

// 함께 복제할 객체는 Actor 바로 안에 없을 수도 있다.
TEST(NetWorldRpc_NestedSubobjectsBecomeParts) {
    ServerWorld server;
    const ObjectHandle actor = server.SpawnDeferred(ObjectTypeIdOf<RpcActor>(), true);
    auto component = server.world->AddComponent<RpcComponent>(actor);
    REQUIRE(component);
    const RootRef<Object> outer = NewItem(server, ObjectTypeIdOf<RpcItem>(), component.Value());
    const RootRef<Object> inner = NewItem(server, ObjectTypeIdOf<RpcItem>(), outer.Handle());
    NetWorldReplication& replication = *server.replication;
    CHECK(replication.PendingRootOf(inner.Handle()).IsNull()); // 더하지 않았다
    REQUIRE(server.AddItem(actor, inner.Handle()));
    CHECK(replication.PendingRootOf(inner.Handle()) == actor);
    CHECK(replication.PendingRootOf(outer.Handle()).IsNull());
    CHECK((replication.WillHaveNumber(inner.Handle()) && !replication.WillHaveNumber({})));
    REQUIRE(server.world->FinishSpawning(actor));
    server.Frame();
    server.Send();
    CHECK((server.Has(actor) && server.Find(inner.Handle()) == server.Find(actor)));
}

// 자기 복제 필드가 없는 component는 복제를 켠 것만 부분이 된다.
TEST(NetWorldRpc_PlainComponentsBecomePartsWhenTurnedOn) {
    ServerWorld server;
    const ObjectHandle actor = server.SpawnDeferred(ObjectTypeIdOf<RpcActor>(), true);
    auto plain = server.world->AddComponent<SceneComponent>(actor);
    REQUIRE(plain);
    NetWorldReplication& replication = *server.replication;
    REQUIRE(server.world->FinishSpawning(actor));
    server.Frame();
    server.Send();
    REQUIRE(server.Has(actor));
    CHECK((replication.PendingRootOf(plain.Value()).IsNull() && !server.Has(plain.Value())));
    CHECK(server.world->With<Component>(
        plain.Value(), [](Component& value) noexcept { return value.SetReplicated(true); }));
    // 켜면 바로 등록된다. 그러지 못했으면 다음 Prepare가 하므로 기다릴 만하다.
    CHECK((server.Has(plain.Value()) || replication.PendingRootOf(plain.Value()) == actor));
    server.Send();
    CHECK(server.Has(plain.Value()));

    // 등록할 메모리가 없던 Actor의 것이다.
    server.failing.FailFromAttempt(1);
    const ObjectHandle late = server.Spawn(ObjectTypeIdOf<RpcActor>(), true);
    server.Frame();
    server.failing.DisableFailure();
    REQUIRE((!server.Has(late) && replication.PendingRootOf(late) == late));
    auto part = server.world->AddComponent<SceneComponent>(late);
    REQUIRE(part);
    CHECK(replication.PendingRootOf(part.Value()).IsNull());
    CHECK(server.world->With<Component>(
        part.Value(), [](Component& value) noexcept { return value.SetReplicated(true); }));
    CHECK(replication.PendingRootOf(part.Value()) == late);
    server.Send();
    CHECK((server.Has(part.Value()) && server.Find(part.Value()) == server.Find(late)));
}

// 딸린 Actor는 RPC를 받지 않지만 인자로 가리킬 수는 있다.
TEST(NetWorldRpc_CompanionsWillHaveNumbers) {
    constexpr CrewMember Members[] = {{.replicated = true}, {}, {}};
    CrewLink link;
    link.Build(Members);
    link.Launch();
    NetWorldReplication& replication = *link.server.replication;
    const ObjectHandle wall = link.There(1);
    // 시작하기 전에는 스스로 복제를 켤 수 있으므로 대상으로도 기다린다.
    CHECK(replication.PendingRootOf(wall) == wall);
    // 시작했지만 메모리가 없어 등록하지 못했다.
    link.server.failing.FailFromAttempt(1);
    link.server.Frame();
    link.server.failing.DisableFailure();
    CHECK(link.server.Find(link.There(0)).IsNull());
    CHECK(link.server.Find(wall).IsNull());
    CHECK((replication.PendingRootOf(wall).IsNull() && replication.WillHaveNumber(wall)));
    link.Settle();
    CHECK(link.IsCompanion(1));
    // 등록했으면 기다릴 것이 없다.
    CHECK(!replication.WillHaveNumber(wall));

    // 아무것도 복제하지 않는 prefab의 것은 번호가 생기지 않는다.
    constexpr CrewMember Quiet[] = {{}, {}};
    CrewLink still;
    still.Build(Quiet);
    still.Launch();
    still.Settle();
    CHECK(!still.server.replication->WillHaveNumber(still.There(0)));
}

} // namespace rocks::net::test::net_world_rpc_pending_tests_file
