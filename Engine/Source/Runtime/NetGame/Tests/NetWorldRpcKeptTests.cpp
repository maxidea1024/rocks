#include "NetWorldReceiverTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetRpcOutbox.h>
#include <World/Actor.generated.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>

// 클라이언트 World에서 시작을 기다리는 RPC다(Docs/Design/GameNetworking 8.15절). 객체를 떼어 내거나
// World가 아직 시작하지 않아도 잃지 않는다.
namespace rocks::net::test::net_world_rpc_kept_tests_file {

using world_fixture::RpcActor;
using world_fixture::RpcItem;

namespace {

// 서버의 object에서 부른다.
NetRpcDrop Submit(ServerWorld& server, ObjectHandle object, StringView name,
                  Span<const void* const> arguments = {}) noexcept {
    NetServerReplication& replication = server.Server();
    const NetObjectPart* part = replication.PartOf(replication.FindReference(object));
    const Span<const NetRpcSchema> rpcs =
        part != nullptr ? replication.Table().At(part->schema)->Rpcs() : Span<const NetRpcSchema>();
    for (uint32 number = 0; number < rpcs.Size(); ++number) {
        if (rpcs[number].FullName() == name) {
            return replication.Rpcs().Submit(object, number, arguments, 0).drop;
        }
    }

    CHECK(false);
    return NetRpcDrop::NotRegistered;
}

struct Glows {
    Glows() noexcept {
        world_fixture::SetRpcHook(
            [](Object& object, void* user) noexcept {
                auto& self = *static_cast<Glows*>(user);
                ++self.calls;
                self.last = object.Handle();
            },
            this);
    }

    ~Glows() {
        world_fixture::SetRpcHook(nullptr, nullptr);
    }

    Glows(const Glows&) = delete;
    Glows& operator=(const Glows&) = delete;

    uint32 calls = 0;
    ObjectHandle last;
};

} // namespace

// 받는 쪽이 떼어 낸 Actor의 소유 객체로 온 것이다. 서버가 번호를 다시 써도 돌 때까지 그 객체가
// 있다.
TEST(NetWorldRpc_ItemsOfReleasedActorsStayForTheirCalls) {
    Glows glows;
    for (const bool runs : {true, false}) {
        glows.calls = 0;
        WorldLink link(false, {}, nullptr, {.maxObjects = 2});
        const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<RpcActor>(), true);
        const RootRef<Object> item = [&]() noexcept {
            World& world = *link.server.world;
            auto made = world.Objects().NewObject<Object>(world.Access(), ObjectTypeIdOf<RpcItem>(),
                                                          actor, "Lamp");
            CHECK(made);
            return made ? Move(made.Value()) : RootRef<Object>();
        }();
        REQUIRE(link.server.AddItem(actor, item.Handle()));
        REQUIRE(link.Step());
        const NetObjectId id = link.server.Find(actor);
        const ObjectHandle here = link.client.Find(id);
        ObjectHandle lamp;
        for (uint32 part = 1; part < link.client.receiver->Replication().PartCount(id); ++part) {
            const ObjectHandle found = link.client.FindPart(id, part);
            lamp = found.IsNull() ? lamp : found;
        }

        REQUIRE((!here.IsNull() && !lamp.IsNull()));
        World& world = *link.client.world;
        REQUIRE(world.HoldsNetObject(here, lamp));
        CHECK(Submit(link.server, item.Handle(), "RpcItem::Glow") == NetRpcDrop::None);
        REQUIRE(link.Step());
        REQUIRE(link.server.Stop(actor, true));
        REQUIRE(link.Step());
        const ObjectHandle next = link.server.Spawn(ObjectTypeIdOf<RpcActor>(), true);
        for (uint32 step = 0; step < 5 && link.Remote(next).IsNull(); ++step) {
            REQUIRE(link.Step());
        }

        REQUIRE((link.server.Find(next).Index() == id.Index() && !link.Remote(next).IsNull()));
        CHECK((link.client.IsLive(here) && world.HoldsNetObject(here, lamp) && glows.calls == 0));
        if (runs) {
            // 시작하지 않은 World의 시작 처리는 없는 것과 같다.
            link.client.receiver->RunRpcs(nullptr);
            CHECK(link.client.receiver->Replication().WaitingRpcCount() == 1);
            REQUIRE(world.BeginPlay());
            link.client.Frame();
            link.client.receiver->RunRpcs(nullptr);
            CHECK((glows.calls == 1 && glows.last == lamp));
        } else {
            CHECK(world.DestroyActor(here)); // 기다리던 것은 갈 곳이 없다
            link.client.Frame();
            REQUIRE(world.BeginPlay());
            link.client.Frame();
            link.client.receiver->RunRpcs(nullptr);
            CHECK(glows.calls == 0);
        }

        CHECK(link.client.receiver->Replication().WaitingRpcCount() == 0);
        CHECK(!world.HoldsNetObject(here, lamp));
    }
}

// 기다리는 것이 있는 채로 부분이 더 온 뒤에 떼어 낸다. 마지막 호출까지 모두 있고, 그 뒤에 한꺼번에
// 놓는다.
TEST(NetWorldRpc_KeptPartsAreReleasedTogether) {
    Glows glows;
    WorldLink link(false);
    const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<RpcActor>(), true);
    RootRef<Object> items[4];
    const auto add = [&](uint32 at) noexcept {
        World& world = *link.server.world;
        const StringView names[] = {"Lamp0", "Lamp1", "Lamp2", "Lamp3"};
        auto made = world.Objects().NewObject<Object>(world.Access(), ObjectTypeIdOf<RpcItem>(),
                                                      actor, names[at]);
        REQUIRE(made);
        items[at] = Move(made.Value());
        REQUIRE(link.server.AddItem(actor, items[at].Handle()));
    };
    REQUIRE(link.Step());
    const ObjectHandle here = link.Remote(actor);
    REQUIRE(!here.IsNull());
    World& world = *link.client.world;
    const usize own = world.CountNetObjects(here); // 엔진이 만든 것(배치 등)이다
    add(0);
    REQUIRE(link.Step());
    CHECK(world.CountNetObjects(here) == own + 1);
    CHECK(Submit(link.server, items[0].Handle(), "RpcItem::Glow") == NetRpcDrop::None);
    REQUIRE(link.Step());
    for (uint32 at = 1; at < 4; ++at) {
        add(at);
    }

    REQUIRE(link.Step());
    CHECK(world.CountNetObjects(here) == own + 4);
    // 가운데 것을 놓아도 나머지의 차례가 어긋나지 않는다.
    REQUIRE(link.server.RemoveItem(actor, items[1].Handle()));
    REQUIRE(link.Step());
    CHECK(world.CountNetObjects(here) == own + 3);
    REQUIRE(link.server.Stop(actor, true));
    REQUIRE(link.Step());
    REQUIRE(link.Step());
    CHECK((link.Remote(actor).IsNull() && link.client.IsLive(here)));
    CHECK((world.CountNetObjects(here) == own + 3 && glows.calls == 0));
    REQUIRE(world.BeginPlay());
    link.client.Frame();
    link.client.receiver->RunRpcs(nullptr);
    CHECK((glows.calls == 1 && world.CountNetObjects(here) == 0));
    CHECK((link.client.IsLive(here) && link.error == ErrorCode::None));
    CHECK(link.client.receiver->Replication().WaitingRpcCount() == 0);
}

// World가 시작하기 전에 온 것이다. 그사이의 시작 처리가 버리지 않는다. 함께 온 파괴도 기다린다.
TEST(NetWorldRpc_CallsWaitForTheWorldToBegin) {
    Glows heard;
    for (const bool ends : {false, true}) {
        heard.calls = 0;
        WorldLink link(false);
        const ObjectHandle actor = link.server.Spawn(ObjectTypeIdOf<RpcActor>(), true);
        REQUIRE(link.Step());
        const ObjectHandle here = link.Remote(actor);
        REQUIRE(!here.IsNull());
        const int32 amount = 3;
        const void* const arguments[] = {&amount};
        CHECK(Submit(link.server, actor, "RpcActor::Shout", arguments) == NetRpcDrop::None);
        if (ends) {
            CHECK(link.server.world->DestroyActor(actor));
        }

        REQUIRE(link.Step());
        link.client.receiver->RunRpcs(nullptr);
        CHECK((heard.calls == 0 && link.client.IsLive(here)));
        REQUIRE(link.client.world->BeginPlay());
        link.client.Frame();
        link.client.receiver->RunRpcs(nullptr);
        link.client.Frame();
        CHECK((heard.calls == 1 && link.client.world->HasActor(here) == !ends));
    }
}

} // namespace rocks::net::test::net_world_rpc_kept_tests_file
