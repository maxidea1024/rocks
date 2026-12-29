#include "NetHostTextTestSupport.h"
#include "NetWorldReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <NetReplication/NetServerLevels.h>
#include <Object/ConstructionContext.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <ReflectionTestFixtures/RpcFixture.generated.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>

// World의 Actor를 복제에 등록하고 푸는 규칙의 시험이다(Docs/Design/GameNetworking 6.23절).
namespace rocks::net::test::net_world_replication_tests_file {

using world_fixture::DerivedReplicatedComponent;
using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedComponent;
using world_fixture::ReplicatedPairActor;

namespace {

// 복제를 연 뒤에 등록하는 클래스다.
class LateClassActor final : public Actor {
    ROCKS_NATIVE_TYPE(LateClassActor, Actor, 0x6b1f0c52d97e4a38ull, 0x9d24e7315fa0c86bull)

public:
    explicit LateClassActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }
};

template <class T>
Result<bool> AddStruct(ModuleRegistration& modules) noexcept {
    return modules.RegisterStructIfAbsent(GeneratedType<T>::Schema(), GeneratedType<T>::Ops());
}

template <class T>
Result<bool> AddClass(ModuleRegistration& modules) noexcept {
    return modules.RegisterIfAbsent(GeneratedType<T>::Schema(), GeneratedType<T>::Ops());
}

// 복제하지 않는 까닭의 글이 expected를 담는지다.
bool IsWhy(ServerWorld& server, ObjectHandle actor, StringView expected) noexcept {
    StringBuilder<128> text(server.allocator);
    server.replication->WhyNotReplicated(actor, text);
    return text.Status() && text.View().Contains(expected, StringComparison::CaseSensitive);
}

struct PairParts {
    ObjectHandle first;
    ObjectHandle second;
};

PairParts PartsOf(ServerWorld& server, ObjectHandle actor) noexcept {
    auto parts =
        server.world->With<ReplicatedPairActor>(actor, [](ReplicatedPairActor& value) noexcept {
            return PairParts{value.first.Handle(), value.second.Handle()};
        });
    CHECK(parts);
    return parts ? parts.Value() : PairParts{};
}

Result<void> PointSecondAt(ServerWorld& server, ObjectHandle actor, ObjectHandle target) noexcept {
    return server.world->With<ReplicatedPairActor>(actor, [&](ReplicatedPairActor& value) noexcept {
        return server.world->Objects().SetReference(server.world->Access(), actor, value.second,
                                                    target);
    });
}

// 등록한 부분이 차례대로 이 객체들인지다. 앞의 base개가 기본 부분이다(루트 포함). 루트 바로 뒤에
// 언제나 있는 NetTransform은 여기서 보고 objects와 base에서는 뺀다.
bool PartsAre(ServerWorld& server, ObjectHandle actor, Span<const ObjectHandle> objects,
              usize base) noexcept {
    const Span<const NetObjectPart> parts = server.Server().Parts(server.Find(actor));
    bool same = parts.Size() == objects.Size() + 1 && parts[0].object == objects[0] &&
                parts[1].serial == 0 && server.world->HoldsNetObject(actor, parts[1].object);
    for (usize index = 1; same && index < objects.Size(); ++index) {
        same = parts[index + 1].object == objects[index] &&
               (parts[index + 1].serial == 0) == (index < base);
    }

    return same;
}

} // namespace

TEST(NetWorldReplication_ActorsAreRegisteredWhileTheyWantIt) {
    ServerWorld server;
    const ObjectHandle local = server.Spawn(ObjectTypeIdOf<Actor>(), false);
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    // 시작하기 전에는 등록하지 않는다.
    CHECK(!server.Has(actor));
    server.Frame();
    CHECK(server.Has(actor) && !server.Has(local) && server.Server().ObjectCount() == 1);
    const NetObjectId first = server.Find(actor);

    REQUIRE(server.SetReplicated(actor, false));
    CHECK(!server.Has(actor) && server.replication->Owners().Count() == 0);
    REQUIRE(server.SetReplicated(actor, true));
    CHECK(server.Has(actor) && !(server.Find(actor) == first));
    REQUIRE(server.SetReplicated(local, true));
    CHECK(server.Has(local));

    REQUIRE(server.world->DestroyActor(actor));
    server.Frame();
    CHECK(!server.Has(actor) && server.Server().ObjectCount() == 1);
    CHECK(server.replication->Owners().Count() == 1);
}

// 복제를 늦게 열어도 앞서 시작한 Actor를 놓치지 않는다.
TEST(NetWorldReplication_ActorsThatStartedEarlierAreFound) {
    ServerWorld server({}, false);
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
    const ObjectHandle deferred = server.SpawnDeferred(ObjectTypeIdOf<Actor>(), true);
    const ObjectHandle leaving = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    server.Frame();
    // 정리를 기다리는 것은 이제 와서 보내지 않는다.
    REQUIRE(server.world->DestroyActor(leaving));
    REQUIRE(server.Open());
    CHECK(!server.Has(actor));
    server.Send();
    CHECK(server.Has(actor) && !server.Has(deferred) && !server.Has(leaving));
    CHECK(server.Server().Parts(server.Find(actor)).Size() == 4);
}

// 파괴를 요청한 Actor는 새로 등록하지 않고, 등록된 것은 정리될 때 푼다.
TEST(NetWorldReplication_EndingActorsAreNotRegisteredAgain) {
    ServerWorld server;
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    const ObjectHandle early = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    REQUIRE(server.world->DestroyActor(early));
    server.Frame();
    CHECK(server.Has(actor) && !server.Has(early));
    REQUIRE(server.world->DestroyActor(actor));
    CHECK(server.Has(actor));
    server.Send();
    server.Frame();
    server.Send();
    CHECK(!server.Has(actor) && server.Server().ObjectCount() == 0);
    // World API 밖에서 파괴해도 풀린다.
    const ObjectHandle outside = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    server.Frame();
    REQUIRE(server.Has(outside));
    REQUIRE(server.world->Objects().RequestDestroy(server.world->Access(), outside));
    server.Frame();
    server.Frame();
    CHECK(server.Server().ObjectCount() == 0 && server.replication->Owners().Count() == 0);
    // 소유물이 있어도 같다.
    const uint32 connection = server.Connect();
    const ObjectHandle owner = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    const ObjectHandle owned = server.Spawn(ObjectTypeIdOf<Actor>(), true, owner);
    server.Frame();
    server.replication->SyncPlayer(connection, owner, owned);
    REQUIRE(server.Connection(owned) == connection);
    REQUIRE(server.world->Objects().RequestDestroy(server.world->Access(), owner));
    server.Send();
    server.Frame();
    server.Frame();
    server.Send();
    CHECK(!server.Has(owner) && server.Has(owned) && server.Connection(owned) == 0);
    CHECK(server.replication->Owners().Count() == 1);
}

// 표를 만든 뒤에 등록된 타입이다.
TEST(NetWorldReplication_TypesOutsideTheTableAreReportedOnce) {
    ServerWorld server;
    GameLogCounter logs(server.allocator);
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    server.Frame();
    using reflection_fixture::ReplicatedStance;
    REQUIRE(
        server.modules.RegisterEnumIfAbsent(GeneratedType<ReplicatedStance>::Schema(),
                                            RuntimeEnumOps{NativeTypeKey<ReplicatedStance>(), {}}));
    REQUIRE(AddStruct<reflection_fixture::ReplicatedHit>(server.modules));
    REQUIRE(AddClass<reflection_fixture::ReplicatedModel>(server.modules));
    const TypeId late = ObjectTypeIdOf<reflection_fixture::ReplicatedModel>();
    CHECK(!server.replication->Types().Contains(late));
    World& world = *server.world;
    RootRef<Object> items[2];
    for (uint32 index = 0; index < 2; ++index) {
        auto made = world.Objects().NewObject<Object>(world.Access(), late, actor,
                                                      index == 0 ? "LateA" : "LateB");
        REQUIRE(made);
        items[index] = Move(made.Value());
        REQUIRE(server.AddItem(actor, items[index].Handle()));
        CHECK(!server.Has(items[index].Handle()) && logs.errors == 1);
    }

    CHECK(server.Has(actor) && world.WantsActorReplication(actor));
    // 다시 열면 표에 있다.
    server.replication.Reset();
    REQUIRE(server.Open());
    server.Send();
    const NetReplicatedTypes& types = server.replication->Types();
    CHECK(types.Contains(late) && server.Has(items[0].Handle()) && server.Has(items[1].Handle()));
    CHECK(types.Contains(ObjectTypeIdOf<Actor>()) && logs.errors == 1);
    items[0] = {};
    items[1] = {};
}

// 복제할 수 없는 클래스를 빼고 열면 두 쪽이 똑같이 빼므로 아무도 모른다. 열지 않고, 고칠 것을 모두
// 알린다.
TEST(NetWorldReplication_RefusesToOpenWithTypesItCannotSend) {
    ServerWorld server;
    GameLogCounter logs(server.allocator);
    server.replication.Reset();
    // 필드의 struct에 bit 멤버가 있다.
    REQUIRE(AddStruct<reflection_fixture::ReplicatedBits>(server.modules));
    REQUIRE(AddClass<reflection_fixture::ReplicatedSwitch>(server.modules));
    CHECK((!server.Open() && logs.replicationErrors == 1));
    CHECK(Has(StringView(logs.last), "ReplicatedSwitch cannot be replicated"));
    // 필드는 보낼 수 있지만 RPC의 인자인 struct가 등록되지 않았다. 처음 만난 것에서 멈추지 않는다.
    REQUIRE(AddClass<reflection_fixture::RpcModel>(server.modules));
    CHECK((!server.Open() && logs.replicationErrors == 3 && !server.replication));
}

TEST(NetWorldReplication_BasePartsFollowTheClass) {
    ServerWorld server;
    World& world = *server.world;
    const TypeId type = ObjectTypeIdOf<ReplicatedPairActor>();
    const ObjectHandle whole = server.Spawn(type, true);
    const ObjectHandle missing = server.SpawnDeferred(type, true);
    const ObjectHandle doubled = server.SpawnDeferred(type, true);
    const ObjectHandle swapped = server.SpawnDeferred(type, true);

    // 시작 전에 첫 부분을 없앤다.
    const PairParts left = PartsOf(server, missing);
    REQUIRE(world.DestroyComponent(left.first));
    // 두 필드가 한 객체를 가리킨다. 가리키지 않게 된 것도 Actor의 component다.
    const PairParts shared = PartsOf(server, doubled);
    REQUIRE(PointSecondAt(server, doubled, shared.first));
    // 필드에 다른 타입을 넣는다.
    const PairParts replaced = PartsOf(server, swapped);
    auto other = world.AddComponent<DerivedReplicatedComponent>(swapped);
    REQUIRE(other && PointSecondAt(server, swapped, other.Value()));
    for (const ObjectHandle actor : {missing, doubled, swapped}) {
        REQUIRE(world.FinishSpawning(actor));
    }

    server.Frame();
    const PairParts parts = PartsOf(server, whole);
    const ObjectHandle all[] = {whole, parts.first, parts.second};
    CHECK(PartsAre(server, whole, all, 3));
    const ObjectHandle one[] = {missing, ObjectHandle{}, left.second};
    CHECK(PartsAre(server, missing, one, 3));
    const ObjectHandle twice[] = {doubled, shared.first, ObjectHandle{}, shared.second};
    CHECK(PartsAre(server, doubled, twice, 3));
    const ObjectHandle changed[] = {swapped, replaced.first, ObjectHandle{}, replaced.second,
                                    other.Value()};
    CHECK(PartsAre(server, swapped, changed, 3));

    // 정리를 기다리는 부분도 빈 자리다.
    const ObjectHandle late = server.Spawn(type, false);
    server.Frame();
    const PairParts ending = PartsOf(server, late);
    REQUIRE(world.DestroyComponent(ending.first));
    REQUIRE(server.SetReplicated(late, true));
    const ObjectHandle rest[] = {late, ObjectHandle{}, ending.second};
    CHECK(PartsAre(server, late, rest, 3));
}

// World가 먼저 끝나면 모두 풀린다. 소유자가 소유물보다 먼저 정리되어도 같다.
TEST(NetWorldReplication_EndingWorldsLeaveNothing) {
    ServerWorld server;
    const uint32 connection = server.Connect();
    ObjectHandle owner;
    ObjectHandle first;
    for (uint32 index = 0; index < 5; ++index) {
        owner = server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), index != 2, owner);
        first = index == 0 ? owner : first;
    }

    server.Frame();
    server.replication->SyncPlayer(connection, first, owner);
    server.Send();
    REQUIRE(server.Connection(owner) == connection && server.Server().ObjectCount() == 4);
    REQUIRE(server.world->EndPlay(EndPlayReason::LevelTransition));
    CHECK(server.Server().ObjectCount() == 0 && server.replication->Owners().Count() == 0);
}

TEST(NetWorldReplication_PartsComeAndGo) {
    ServerWorld server;
    World& world = *server.world;
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    RootRef<Object> early = server.Item(actor);
    REQUIRE(server.AddItem(actor, early.Handle()));
    server.Frame();
    REQUIRE(server.Server().Parts(server.Find(actor)).Size() == 3);

    // 복제 필드가 enabled뿐인 component는 부분이 아니다.
    auto plain = world.AddComponent<SceneComponent>(actor);
    auto added = world.AddComponent<ReplicatedComponent>(actor);
    REQUIRE(plain && added);
    CHECK(!server.Has(plain.Value()) && server.Has(added.Value()));
    // 끝내기 전에는 더하지 않는다. 그사이 껐다 켜도 같다.
    auto deferred = world.AddComponentDeferred<ReplicatedComponent>(actor);
    REQUIRE(deferred);
    CHECK(!server.Has(deferred.Value()));
    REQUIRE(server.SetReplicated(actor, false));
    CHECK(!server.Has(added.Value()) && !server.Has(early.Handle()));
    REQUIRE(server.SetReplicated(actor, true));
    CHECK(server.Has(added.Value()) && server.Has(early.Handle()));
    CHECK(!server.Has(deferred.Value()));
    REQUIRE(world.FinishAddingComponent(deferred.Value()));
    CHECK(server.Find(deferred.Value()) == server.Find(actor));

    REQUIRE(world.DestroyComponent(added.Value()));
    REQUIRE(world.Objects().RequestDestroy(world.Access(), deferred.Value()));
    server.Frame();
    server.Frame();
    CHECK(!server.Has(added.Value()) && !server.Has(deferred.Value()));
    REQUIRE(server.RemoveItem(actor, early.Handle()));
    CHECK(!server.Has(early.Handle()));
    REQUIRE(server.AddItem(actor, early.Handle()));
    CHECK(server.Has(early.Handle()));
    CHECK(server.Server().Parts(server.Find(actor)).Size() == 3);

    // 등록하지 않은 Actor에 더한 것은 등록할 때 읽는다.
    const ObjectHandle later = server.Spawn(ObjectTypeIdOf<Actor>(), false);
    server.Frame();
    auto part = world.AddComponent<ReplicatedComponent>(later);
    RootRef<Object> item = server.Item(later);
    REQUIRE(part && server.AddItem(later, item.Handle()));
    CHECK(!server.Has(part.Value()) && !server.Has(item.Handle()));
    REQUIRE(server.SetReplicated(later, true));
    CHECK(server.Has(part.Value()) && server.Has(item.Handle()));
}

TEST(NetWorldReplication_StoppedActorsStayStopped) {
    ServerWorld server;
    const uint32 connection = server.Connect();
    for (const bool keep : {true, false}) {
        const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<Actor>(), true);
        server.Frame();
        server.Send();
        const NetObjectId object = server.Find(actor);
        REQUIRE(server.Reaches(connection, actor));
        REQUIRE(server.Stop(actor, keep));
        CHECK(!server.Has(actor) && !server.Server().IsRegistered(object));
        CHECK(server.replication->Owners().Count() == 0);
        // 다른 설정을 고치거나 모두 훑어도 되살아나지 않는다.
        REQUIRE(server.Configure(actor, NetFilterKind::Always, true));
        CHECK(!server.Has(actor));
        REQUIRE(server.SetReplicated(actor, true));
        CHECK(server.Has(actor) && !(server.Find(actor) == object));
        REQUIRE(server.SetReplicated(actor, false));
    }
}

TEST(NetWorldReplication_FiltersFollowTheSettings) {
    ServerWorld server;
    const uint32 mine = server.Connect();
    const uint32 other = server.Connect();
    const ObjectHandle controller = server.Spawn(ObjectTypeIdOf<Actor>(), false);
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<Actor>(), true, controller);
    REQUIRE(server.Configure(actor, NetFilterKind::OwnerOnly, false));
    server.Frame();
    // 소유 연결을 모르는 동안에는 아무에게도 가지 않는다.
    CHECK(server.Has(actor) && !server.Reaches(mine, actor) && !server.Reaches(other, actor));
    server.replication->SyncPlayer(mine, controller, {});
    CHECK(server.Reaches(mine, actor) && !server.Reaches(other, actor));

    // 다시 등록하지 않고 바꾼다.
    const NetObjectId object = server.Find(actor);
    REQUIRE(server.Configure(actor, NetFilterKind::Always, false));
    CHECK(server.Find(actor) == object && server.Reaches(other, actor));
    GameLogCounter logs(server.allocator);
    REQUIRE(server.Configure(actor, NetFilterKind::Custom, false));
    REQUIRE(server.Configure(actor, NetFilterKind::OwnerOnly, false));
    CHECK(!server.Reaches(other, actor));
    // 이름을 정하지 않았으면 소유한 쪽에만 간다. 모두에게 새는 것보다 낫다. 판정할 때 정하고 한 번
    // 알린다.
    REQUIRE(server.Configure(actor, NetFilterKind::Always, false));
    REQUIRE(server.Configure(actor, NetFilterKind::Custom, false));
    for (uint32 pass = 0; pass < 2; ++pass) {
        server.Send();
        CHECK(server.Reaches(mine, actor) && !server.Reaches(other, actor));
    }

    CHECK(logs.replicationErrors == 1 && logs.errors == 0 && logs.warnings == 0);

    // 소유자가 바뀔 때 앞 소유자에게 남길지는 그때의 설정이다.
    const ObjectHandle second = server.Spawn(ObjectTypeIdOf<Actor>(), false);
    server.replication->SyncPlayer(other, second, {});
    for (const bool keep : {true, false}) {
        REQUIRE(server.Configure(actor, NetFilterKind::OwnerOnly, keep));
        REQUIRE(server.SetOwner(actor, controller));
        server.Deliver(mine);
        REQUIRE(server.Server().RecordState(mine, object) == NetRecordState::Present);
        REQUIRE(server.SetOwner(actor, second));
        CHECK((server.Server().RecordState(mine, object) == NetRecordState::Paused) == keep);
        CHECK(server.Connection(actor) == other);
    }
}

// 할당이 어디에서 실패해도 다음 송신이 모두 되돌린다.
TEST(NetWorldReplication_FailedAllocationsAreRetried) {
    for (const bool lasting : {false, true}) {
        bool reached = true;
        uint32 failures = 0;
        for (uint64 attempt = 1; reached; ++attempt) {
            ServerWorld server;
            World& world = *server.world;
            GameLogCounter logs(server.allocator);
            const uint32 connection = server.Connect();
            const ObjectHandle controller = server.Spawn(ObjectTypeIdOf<Actor>(), false);
            const ObjectHandle pawn = server.Spawn(ObjectTypeIdOf<Actor>(), false, controller);
            const ObjectHandle actor =
                server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true, pawn);
            auto part = world.AddComponent<ReplicatedComponent>(actor);
            RootRef<Object> item = server.Item(actor);
            REQUIRE(part && server.AddItem(actor, item.Handle()));
            // 처음 한 번 모두 훑는 것이 실패를 가리지 않게 먼저 치른다.
            server.Send();
            if (lasting) {
                server.failing.FailFromAttempt(attempt);
            } else {
                server.failing.FailOnAttempt(attempt);
            }

            server.Frame();
            server.replication->SyncPlayer(connection, controller, actor);
            reached = server.failing.Attempts() >= attempt;
            // 남에게 새지 않는다.
            CHECK(server.Connection(actor) == 0 || server.Connection(actor) == connection);
            if (lasting) {
                server.Send();
            }

            server.failing.DisableFailure();
            server.replication->SyncPlayer(connection, controller, actor);
            server.Send();
            const PairParts parts = PartsOf(server, actor);
            const ObjectHandle all[] = {actor, parts.first, parts.second, part.Value(),
                                        item.Handle()};
            // 실패한 것이 뒤로 갈 수 있다. 더한 차례는 약속이 아니다.
            const ObjectHandle late[] = {actor, parts.first, parts.second, item.Handle(),
                                         part.Value()};
            CHECK(PartsAre(server, actor, all, 3) || PartsAre(server, actor, late, 3));
            CHECK(server.Connection(actor) == connection);
            // 등록이 늦었으면 조종은 그다음 송신에 정해진다.
            server.replication->SyncPlayer(connection, controller, actor);
            CHECK(server.Server().ControllerOf(server.Find(actor)) == connection);
            CHECK(world.WantsActorReplication(actor));
            failures += reached;
        }

        CHECK(failures > 5);
    }
}

// 다시 해도 될 수 없는 것은 한 번 알리고 그것만 뺀다.
TEST(NetWorldReplication_PermanentFailuresAreReportedOnce) {
    NetServerReplicationDesc desc;
    desc.maxObjects = 2;
    ServerWorld server(desc);
    GameLogCounter logs(server.allocator);
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    server.Frame();
    REQUIRE(server.Has(actor));
    const ObjectHandle refused = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    server.Frame();
    CHECK(!server.Has(refused) && !server.world->WantsActorReplication(refused));
    CHECK(IsWhy(server, refused, "it could not be registered: "));
    CHECK(logs.errors == 1);
    REQUIRE(server.Configure(refused, NetFilterKind::Always, false));
    server.Send();
    CHECK(!server.Has(refused) && logs.errors == 1);
    // 자리가 난 뒤 다시 켜면 된다.
    REQUIRE(server.world->DestroyActor(refused));
    server.Frame();

    // 부분은 루트와 NetTransform까지 256개다.
    constexpr usize Limit = 254;
    Array<RootRef<Object>> items(server.allocator);
    for (usize index = 0; index < Limit + 2; ++index) {
        REQUIRE(items.TryPushBack(server.Item(actor)));
        REQUIRE(server.AddItem(actor, items.Last().Handle()));
    }

    CHECK(server.Server().Parts(server.Find(actor)).Size() == Limit + 2);
    CHECK(server.Has(items[Limit - 1].Handle()) && !server.Has(items[Limit].Handle()));
    CHECK(logs.errors == 3 && server.world->WantsActorReplication(actor));
    // 다시 맞춰도 또 알리지 않는다.
    REQUIRE(server.Configure(actor, NetFilterKind::Always, false));
    CHECK(logs.errors == 3);
    // 자리가 나면 다시 맞출 때 들어간다. 뺐다가 다시 더한 것은 다시 알린다.
    REQUIRE(server.RemoveItem(actor, items[0].Handle()));
    REQUIRE(server.Configure(actor, NetFilterKind::Spatial, false));
    CHECK(server.Has(items[Limit].Handle()) && logs.errors == 3);
    REQUIRE(server.RemoveItem(actor, items[Limit + 1].Handle()));
    REQUIRE(server.AddItem(actor, items[Limit + 1].Handle()));
    CHECK(!server.Has(items[Limit + 1].Handle()) && logs.errors == 4);
    items.Clear();
}

TEST(NetWorldReplication_RefusedActorsCanBeTurnedOnAgain) {
    NetServerReplicationDesc desc;
    desc.maxObjects = 2;
    ServerWorld server(desc);
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    server.Frame();
    const ObjectHandle refused = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    server.Frame();
    REQUIRE(server.SetReplicated(actor, false));
    CHECK(!server.Has(refused));
    REQUIRE(server.SetReplicated(refused, true));
    CHECK(server.Has(refused) && !server.Has(actor));
    // 앞의 실패는 잊는다.
    REQUIRE(server.SetReplicated(refused, false));
    CHECK(IsWhy(server, refused, "Replicates is off"));
}

// 등록하지 않은 Actor마다 그 까닭을 말한다(net.object).
TEST(NetWorldReplication_TellsWhyActorsAreNotReplicated) {
    ServerWorld server;
    server.Frame();
    const ObjectHandle off = server.Spawn(ObjectTypeIdOf<Actor>(), false);
    server.Frame();
    CHECK(IsWhy(server, off, "Replicates is off"));
    const ObjectHandle early = server.SpawnDeferred(ObjectTypeIdOf<Actor>(), true);
    CHECK(IsWhy(server, early, "it has not started yet"));
    const ObjectHandle stopped = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    server.Frame();
    REQUIRE(server.Has(stopped));
    REQUIRE(server.Stop(stopped, true));
    CHECK(!server.Has(stopped) && IsWhy(server, stopped, "its replication was stopped"));
    // 메모리가 없어 등록하지 못한 것은 다음 송신에 다시 한다.
    server.failing.FailFromAttempt(1);
    const ObjectHandle late = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    server.Frame();
    server.failing.DisableFailure();
    REQUIRE(!server.Has(late));
    CHECK(IsWhy(server, late, "it is registered in the next send pass"));
    server.Send();
    CHECK(server.Has(late));
    server.typeSet.Hold(RegisterNativeClass<LateClassActor>(server.types));
    const ObjectHandle unlisted = server.Spawn(ObjectTypeIdOf<LateClassActor>(), true);
    server.Frame();
    CHECK(!server.Has(unlisted) && IsWhy(server, unlisted, "registered after the world opened"));
    REQUIRE(server.world->DestroyActor(off));
    CHECK(IsWhy(server, off, "it is being destroyed"));
    server.Frame();
    CHECK(IsWhy(server, off, "it is being destroyed"));
}

// 출처를 모르는 prefab Actor(장부에만 있는 것)는 등록하지 않고 prefab마다 한 번 알린다. key가 없는
// 레벨(코드로 만든 것)은 클라이언트에 없으므로, 거기 놓인 Actor는 실행 중에 생긴 것처럼 등록한다.
TEST(NetWorldReplication_UnknownPrefabsAndUnkeyedLevels) {
    ServerWorld server;
    World& world = *server.world;
    GameLogCounter logs(server.allocator);
    const auto ignore = [](ObjectHandle, uint32, uint32, void*) noexcept {};
    REQUIRE(world.BindActorLedger(ignore, nullptr));
    for (uint32 index = 0; index < 3; ++index) {
        RootRef<Object> held[1];
        {
            auto permit = world.BeginExternalCreation();
            REQUIRE(permit);
            auto context = permit.Value().CreateContext(server.allocator);
            REQUIRE(context);
            auto made = context.Value()->Create<Actor>(ObjectTypeIdOf<Actor>());
            REQUIRE(made);
            const ObjectHandle roots[] = {made.Value()};
            REQUIRE(context.Value()->Commit(Span<const ObjectHandle>(roots, 1),
                                            Span<RootRef<Object>>(held, 1)));
        }

        const ObjectHandle actor = held[0].Handle();
        const Guid ids[] = {Guid{0x4e57, index + 1}};
        ActorAdoptGroup groups[1];
        groups[0].actorCount = 1;
        // 둘째와 셋째는 같은 prefab이다.
        groups[0].ledgerEntry = index == 0 ? 1 : 2;
        ActorAdoptOptions options;
        options.entityIds = ids;
        options.groups = groups;
        REQUIRE(world.AdoptActors(Span<RootRef<Object>>(held, 1), options));
        REQUIRE(server.SetReplicated(actor, true));
        server.Frame();
        CHECK((!server.Has(actor) && logs.errors == (index == 0 ? 1u : 2u)));
        CHECK(IsWhy(server, actor, "it was spawned from a prefab before the server opened"));
    }

    world.UnbindActorLedger();

    WorldDesc desc;
    desc.name = "Author";
    desc.context = {0x4e57523100000000ull, 2};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.kind = WorldKind::Editor;
    World author(server.allocator, server.types, desc);
    REQUIRE(author.Initialize());
    auto source = author.CreateLevel("Source");
    REQUIRE(source);
    SpawnParams params;
    params.level = source.Value();
    for (uint32 index = 0; index < 2; ++index) {
        auto placed = author.SpawnActor<ReplicatedActor>(params);
        REQUIRE(placed);
        REQUIRE(author.With<Actor>(
            placed.Value(), [](Actor& value) noexcept { return value.SetReplicated(true); }));
    }

    auto bytes =
        SaveObjectGraph(server.allocator, author.Objects(), author.Access(), source.Value());
    REQUIRE(bytes);
    {
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        ObjectGraphLoadOptions options;
        options.worldOnlyCreationKey = permit.Value().CreationKey();
        auto loaded = LoadObjectGraph(server.allocator, world.Objects(), server.types,
                                      world.Access(), bytes.Value().View(), options);
        REQUIRE(loaded);
        REQUIRE(world.AdoptLevel(Move(loaded.Value())));
    }

    server.Frame();
    uint32 placed = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        placed += world.IsActorFromLevel(actor) && server.Has(actor) ? 1u : 0u;
    });
    CHECK(placed == 2 && server.Server().ObjectCount() == 2);
    CHECK(server.Server().Levels().PublishedCount() == 0);
    server.Send();
    CHECK((logs.warnings == 0 && logs.errors == 2));
    REQUIRE(author.Shutdown());
}

// 표를 만들다 메모리가 없으면 여는 것이 실패하고, 다시 열 수 있다.
TEST(NetWorldReplication_OpeningFailsWithoutMemory) {
    ServerWorld server({}, false);
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<Actor>(), true);
    server.Frame();
    REQUIRE(server.Open());
    const usize typeCount = server.replication->Types().Table().Count();
    server.replication.Reset();
    uint64 attempt = 1;
    for (;; ++attempt) {
        server.failing.FailOnAttempt(attempt);
        auto opened = server.Open();
        const bool reached = server.failing.Attempts() >= attempt;
        server.failing.DisableFailure();
        if (!reached) {
            REQUIRE(opened);
            break;
        }

        CHECK(opened || opened.Error() == ErrorCode::OutOfMemory);
        // 빠진 타입이 있는 채로 열리면 번호가 상대와 어긋난다.
        CHECK(!opened || server.replication->Types().Table().Count() == typeCount);
        server.replication.Reset();
        attempt += attempt / 64;
    }

    CHECK(attempt > 10);
    server.Send();
    CHECK(server.Has(actor));
    const NetReplicatedTypes& types = server.replication->Types();
    CHECK(types.Contains(ObjectTypeIdOf<Actor>()));
    CHECK(types.Contains(ObjectTypeIdOf<ReplicatedComponent>()));
    CHECK(types.Contains(ObjectTypeIdOf<world_fixture::ReplicatedItem>()));
    // RPC만 있는 클래스다.
    CHECK(types.Contains(ObjectTypeIdOf<world_fixture::RpcActor>()));
    CHECK(types.Contains(ObjectTypeIdOf<world_fixture::RpcComponent>()));
    CHECK(types.Contains(ObjectTypeIdOf<world_fixture::RpcItem>()));
    CHECK(!types.Contains(ObjectTypeIdOf<SceneComponent>()));
    CHECK(!types.Contains(ObjectTypeIdOf<Component>()));
    // 없앤 뒤에는 World의 알림을 받지 않는다.
    server.replication.Reset();
    REQUIRE(server.SetReplicated(actor, false));
    REQUIRE(server.world->DestroyActor(actor));
    server.Frame();
}

} // namespace rocks::net::test::net_world_replication_tests_file
