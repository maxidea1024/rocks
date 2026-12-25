#include "NetWorldReceiverTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 받은 상태로 클라이언트 World를 만드는 규칙의 시험이다(Docs/Design/GameNetworking 6.24절).
namespace rocks::net::test::net_world_receiver_tests_file {

using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedComponent;
using world_fixture::ReplicatedItem;
using world_fixture::ReplicatedPairActor;

namespace {

template <class T, class Function>
void Use(World& world, ObjectHandle object, Function&& function) noexcept {
    auto borrow = world.Objects().Resolve<T>(world.Access(), object);
    REQUIRE(borrow);
    auto value = borrow.Value().Get();
    REQUIRE(value);
    function(*value.Value());
}

} // namespace

// 서버의 Actor가 생기고 바뀌고 없어진다. 받은 Actor에는 권한이 없다.
TEST(NetWorldReceiver_FollowsTheServer) {
    WorldLink link;
    const ObjectHandle first = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    const ObjectHandle second = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true, first);
    SetScore(*link.server.world, first, 41);
    REQUIRE(link.Step());
    const ObjectHandle mine = link.Remote(first);
    const ObjectHandle owned = link.Remote(second);
    REQUIRE((link.client.IsLive(mine) && link.client.IsLive(owned)));
    World& world = *link.client.world;
    CHECK(ScoreOf(world, mine) == 41);
    CHECK((!link.client.HasAuthority(mine) && world.IsActorReceived(mine)));
    CHECK(link.client.receiver->Find(mine) == link.server.Find(first));
    auto owner = world.With<Actor>(owned, [](Actor& value) noexcept { return value.Owner(); });
    CHECK((owner && owner.Value() == mine));

    // 다음 frame에 시작한다.
    REQUIRE(link.Step());
    CHECK(world.GetActorState(mine).Value() == ActorState::Playing);
    SetScore(*link.server.world, first, 42);
    REQUIRE(link.Step());
    CHECK(ScoreOf(world, mine) == 42);

    CHECK(link.server.world->DestroyActor(first));
    REQUIRE(link.Step());
    CHECK((!link.client.IsLive(mine) && link.client.IsLive(owned)));
    CHECK(link.client.receiver->Find(mine).IsNull());
    CHECK(link.error == ErrorCode::None);
}

// 서버가 BeginPlay를 알리기 전에 받은 것도 게임 중에 만든 Actor다. BeginPlay 뒤에 시작한다.
TEST(NetWorldReceiver_CreatesActorsBeforePlay) {
    WorldLink link(false);
    const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    REQUIRE(link.Step());
    World& world = *link.client.world;
    const ObjectHandle mine = link.Remote(actor);
    REQUIRE(link.client.IsLive(mine));
    CHECK(world.GetActorState(mine).Value() == ActorState::Initialized);
    CHECK(!world.IsActorFromLevel(mine));
    SetScore(*link.server.world, actor, 7);
    REQUIRE(link.Step());
    CHECK(ScoreOf(world, mine) == 7);
    REQUIRE(world.BeginPlay());
    REQUIRE(link.Step());
    CHECK(world.GetActorState(mine).Value() == ActorState::Playing);
}

// 클라이언트 World의 쓰레기를 모두 치운다. World가 나눠 하던 수집이 있으면 끝날 때까지 frame을
// 돌린다.
void CollectAll(WorldLink& link) noexcept {
    World& world = *link.client.world;
    for (uint32 frame = 0; frame < 300; ++frame) {
        auto collected = world.Objects().Collect(world.Access());
        if (collected) {
            return;
        }

        REQUIRE(collected.Error() == ErrorCode::Busy);
        link.client.Frame();
    }

    CHECK(false);
}

// 처음부터 가진 Component, 더한 Component, Component가 아닌 객체가 모두 제자리에 생기고 없어진다.
TEST(NetWorldReceiver_BuildsEveryPart) {
    GameLogCounter logs(NetAllocator());
    WorldLink link;
    ServerWorld& server = link.server;
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
    REQUIRE(link.Step());
    REQUIRE(link.Step());
    const ObjectHandle mine = link.Remote(actor);
    const NetObjectId id = server.Find(actor);
    World& world = *link.client.world;
    ObjectHandle first;
    ObjectHandle second;
    Use<ReplicatedPairActor>(world, mine, [&](ReplicatedPairActor& value) noexcept {
        first = value.first.Handle();
        second = value.second.Handle();
    });
    CHECK((link.client.FindPart(id, 1) == first && link.client.FindPart(id, 2) == second));

    auto added = server.world->AddComponent<ReplicatedComponent>(actor);
    REQUIRE(added);
    RootRef<Object> item = server.Item(actor);
    RootRef<Object> other = server.Item(actor);
    REQUIRE((server.AddItem(actor, item.Handle()) && server.AddItem(actor, other.Handle())));
    REQUIRE(link.Step());
    CHECK(link.client.receiver->Replication().PartCount(id) == 6);
    const ObjectHandle component = link.client.FindPart(id, 3);
    const ObjectHandle object = link.client.FindPart(id, 4);
    const ObjectHandle another = link.client.FindPart(id, 5);
    REQUIRE((!component.IsNull() && !object.IsNull() && !another.IsNull()));
    CHECK(world.GetOwningActor(component) == mine);
    CHECK(world.GetComponentState(component).Value() != ComponentState::Constructed);

    // 가리키는 곳이 없어도 부분인 동안 살아 있다.
    CollectAll(link);
    CHECK(world.Objects().GetOuter(world.Access(), object).Value() == mine);

    CHECK(!world.HoldsReceivedObject(mine, component));
    CHECK((world.HoldsReceivedObject(mine, object) && !world.DropReceivedObject(mine, component)));
    CHECK(world.NewReceivedObject({}, ObjectTypeIdOf<ReplicatedItem>()).Error() ==
          ErrorCode::StaleHandle);

    // 하나씩 뺀다.
    REQUIRE(server.RemoveItem(actor, item.Handle()));
    REQUIRE(server.world->DestroyComponent(added.Value()));
    ObjectHandle plain;
    Use<ReplicatedPairActor>(*server.world, actor, [&](ReplicatedPairActor& value) noexcept {
        plain = value.first.Handle();
    });
    REQUIRE(server.world->DestroyComponent(plain));
    REQUIRE(link.Step());
    REQUIRE(link.Step());
    CollectAll(link);
    CHECK(!world.Objects().GetOuter(world.Access(), object));
    CHECK(world.Objects().GetOuter(world.Access(), another));
    CHECK((!world.GetComponentState(component) && !world.GetComponentState(first)));
    CHECK(world.GetComponentState(second));

    // Actor와 함께 놓는다.
    REQUIRE(server.world->DestroyActor(actor));
    REQUIRE(link.Step());
    REQUIRE(link.Step());
    CollectAll(link);
    CHECK(!world.Objects().GetOuter(world.Access(), another));
    // 모두 서버가 한 일이라 알릴 것이 없다.
    CHECK((logs.warnings == 0 && logs.errors == 0));
}

// 받은 Actor의 수명은 서버가 정한다. 서버가 놓으면 그때부터 이쪽에서 센다.
TEST(NetWorldReceiver_LifeSpanWaitsForTheServer) {
    GameLogCounter logs(NetAllocator());
    WorldLink link;
    const ObjectHandle kept = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    REQUIRE((link.Step() && link.Step()));
    const ObjectHandle mine = link.Remote(kept);
    World& world = *link.client.world;
    REQUIRE(world.With<Actor>(mine, [](Actor& value) noexcept { return value.SetLifeSpan(0.05); }));
    for (uint32 frame = 0; frame < 20; ++frame) {
        REQUIRE(link.Step());
    }

    CHECK(link.client.IsLive(mine));
    REQUIRE(link.server.Stop(kept, true));
    REQUIRE(link.Step());
    CHECK((link.client.IsLive(mine) && link.client.receiver->Find(mine).IsNull()));
    // 놓은 뒤에도 권한은 없다.
    CHECK((world.IsActorReceived(mine) && !link.client.HasAuthority(mine)));
    for (uint32 frame = 0; frame < 20; ++frame) {
        REQUIRE(link.Step());
    }

    CHECK((!world.HasActor(mine) && logs.warnings == 0));
}

// 이쪽 코드가 받은 것을 없애거나 복제 클래스를 만들면 타입마다 한 번 알린다.
TEST(NetWorldReceiver_WarnsAboutLocalChanges) {
    GameLogCounter logs(NetAllocator());
    WorldLink link;
    World& world = *link.client.world;
    ObjectHandle actors[3];
    for (ObjectHandle& actor : actors) {
        actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
    }

    REQUIRE((link.Step() && link.Step()));
    // 평범한 로컬 Actor는 알리지 않는다.
    auto plain = world.SpawnActor<Actor>();
    REQUIRE((plain && link.Step()));
    CHECK((link.client.HasAuthority(plain.Value()) && logs.warnings == 0));

    // 받은 Actor에 더한 것과 로컬 Actor에 더한 것이 같은 타입이다.
    REQUIRE(world.AddComponent<ReplicatedComponent>(link.Remote(actors[0])));
    CHECK(logs.warnings == 1);
    REQUIRE(world.AddComponent<ReplicatedComponent>(plain.Value()));
    CHECK(logs.warnings == 1);
    REQUIRE((world.SpawnActor<ReplicatedActor>() && link.Step()));
    CHECK(logs.warnings == 2);

    // 부분 하나, 이어서 Actor 둘이다. 서버의 다음 값은 갈 곳이 없을 뿐이다.
    const NetObjectId id = link.server.Find(actors[0]);
    REQUIRE((world.DestroyComponent(link.client.FindPart(id, 1)) && link.Step()));
    CHECK(logs.warnings == 3);
    REQUIRE(world.DestroyActor(link.Remote(actors[1])));
    REQUIRE((world.DestroyActor(link.Remote(actors[2])) && link.Step() && link.Step()));
    CHECK(logs.warnings == 4);
    for (const ObjectHandle actor : actors) {
        REQUIRE(link.server.world->DestroyActor(actor));
    }

    REQUIRE((link.Step() && link.Step()));
    CHECK((logs.warnings == 4 && logs.errors == 0 && link.error == ErrorCode::None));
}

// World가 끝나며 없앤 것은 알리지 않는다. 받는 쪽을 먼저 없애면 Actor는 남는다.
TEST(NetWorldReceiver_WorldOutlivesTheReceiver) {
    GameLogCounter logs(NetAllocator());
    for (const bool first : {true, false}) {
        // 시작하지 않은 Actor가 가진 객체도 World를 닫는 데 방해가 되지 않는다.
        WorldLink link(first);
        const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
        const RootRef<Object> item = link.server.Item(actor);
        REQUIRE(link.server.AddItem(actor, item.Handle()));
        REQUIRE((link.Step() && link.Step()));
        const ObjectHandle mine = link.Remote(actor);
        REQUIRE(!link.client.FindPart(link.server.Find(actor), 1).IsNull());
        if (first) {
            link.client.receiver.Reset();
            link.client.Frame();
            CHECK(link.client.IsLive(mine));
        }

        CHECK(link.client.world->Shutdown());
    }

    CHECK(logs.warnings == 0);
}

// 어느 할당이 실패해도 다음에 모두 맞는다. 반만 만든 것이 남지 않는다.
TEST(NetWorldReceiver_RecoversFromEveryFailedAllocation) {
    for (const bool ofWorld : {false, true}) {
        bool failed = true;
        for (uint64 attempt = 1; failed; ++attempt) {
            REQUIRE(attempt < 5'000);
            WorldLink link;
            ServerWorld& server = link.server;
            const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
            const ObjectHandle other = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true, actor);
            RootRef<Object> item = server.Item(actor);
            REQUIRE(server.AddItem(actor, item.Handle()));
            REQUIRE(server.world->AddComponent<ReplicatedComponent>(actor));
            server.Frame();
            server.Send();
            rocks::test::NFailAllocator& failing = ofWorld ? link.client.objects : server.failing;
            const uint64 before = failing.Attempts();
            failing.FailOnAttempt(before + attempt);
            (void)link.Exchange();
            failed = failing.Attempts() >= before + attempt;
            failing.DisableFailure();
            for (uint32 step = 0; step < 4; ++step) {
                REQUIRE(link.Step());
            }

            const NetObjectId id = server.Find(actor);
            const ObjectHandle mine = link.Remote(actor);
            REQUIRE((link.client.IsLive(mine) && link.client.IsLive(link.Remote(other))));
            CHECK(link.client.receiver->Replication().PartCount(id) == 5);
            for (uint32 part = 1; part < 5; ++part) {
                CHECK(!link.client.FindPart(id, part).IsNull());
            }

            uint32 count = 0;
            link.client.world->ForEachActor([&](ObjectHandle) noexcept { ++count; });
            uint32 expected = 0;
            server.world->ForEachActor([&](ObjectHandle) noexcept { ++expected; });
            CHECK((count == expected && link.error == ErrorCode::None));
        }
    }
}

} // namespace rocks::net::test::net_world_receiver_tests_file
