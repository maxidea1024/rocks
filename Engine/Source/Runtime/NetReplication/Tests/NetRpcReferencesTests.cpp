#include "NetRpcTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetClientLevels.h>
#include <NetReplication/NetPlacedDirectory.h>
#include <NetReplication/NetServerLevels.h>

// RPC 인자의 객체 참조와, 클라이언트가 자기 객체의 번호를 찾는 것의 시험이다(Docs/Design/
// GameNetworking 8.16절).
namespace rocks::net::test {
namespace net_rpc_references_tests_file {

using namespace reflection_fixture;

const Guid LevelKey{0x4c56, 1};
constexpr NetPlacedName DoorName{.entity = Guid{0xACE, 1}, .index = 2, .layout = 0x5EED};

// 레벨에 저장된 객체 하나를 아는 쪽이다.
class DoorPlace final : public NetPlacedDirectory {
public:
    Result<NetPlacedName> Describe(ObjectHandle object) noexcept override {
        return error != ErrorCode::None
                   ? Result<NetPlacedName>::Failure(error)
                   : Result<NetPlacedName>::Success(object == door ? name : NetPlacedName{});
    }

    Result<NetPlacedLookup> Find(const NetPlacedName& asked) noexcept override {
        ++finds;
        if (error != ErrorCode::None) {
            return Result<NetPlacedLookup>::Failure(error);
        }

        NetPlacedLookup found;
        if (asked.entity == name.entity && asked.index == name.index) {
            found.layoutDiffers = asked.layout != name.layout;
            found.object = found.layoutDiffers ? ObjectHandle{} : door;
        }

        return Result<NetPlacedLookup>::Success(found);
    }

    bool IsEnded(ObjectHandle) const noexcept override {
        return false;
    }

    Guid LevelKeyOf(ObjectHandle) const noexcept override {
        return level;
    }

    uint64 Revision() const noexcept override {
        return 1;
    }

    ObjectHandle door{};
    NetPlacedName name = DoorName;
    Guid level = LevelKey;
    ErrorCode error = ErrorCode::None;
    uint32 finds = 0;
};

// 두 쪽이 같은 레벨을 올렸고, 그 안에 복제하지 않는 문이 있다.
struct Doors {
    explicit Doors(ReplicationTypes& types_) noexcept
        : types(types_), bed(types_, {.serverPlaces = &there, .clientPlaces = &here}),
          object(bed.Add<RpcCommands>()), door(bed.server.Make<ReplicatedWriter>()),
          mine(MakeHere()), none(types_.allocator) {
        there.door = door.Handle();
        here.door = mine.Handle();
    }

    Doors(const Doors&) = delete;
    Doors& operator=(const Doors&) = delete;

    RootRef<ReplicatedWriter> MakeHere() noexcept {
        auto made = bed.client.registry.NewObject<ReplicatedWriter>(
            bed.client.host.access, TypeIdOf<ReplicatedWriter>(), {}, {});
        CHECK(made);
        return made ? Move(made.Value()) : RootRef<ReplicatedWriter>();
    }

    // 이 연결이 레벨을 올렸다고 서버가 알게 한다.
    void OpenLevel() noexcept {
        NetServerLevels& levels = bed.server.replication.Levels();
        auto added = levels.TryAdd({.key = LevelKey, .rosterHash = 1});
        REQUIRE(added);
        level = added.Value();
        REQUIRE(levels.Publish(level));
        auto loaded = bed.client.replication.Levels().TryAdd(
            {.key = LevelKey, .name = "Doors", .rosterHash = 1});
        REQUIRE(loaded);
        serial = loaded.Value();
        Report();
        TestMessages down(types.allocator);
        bed.server.Pass();
        levels.SendMessages(bed.connection, down, &bed.server.stats);
        while (down.DeliverNext(bed.server, bed.client, bed.connection)) {
        }

        CHECK(levels.LinkOf(bed.connection, LevelKey) == NetLevelLink::Open);
    }

    // 이 연결이 올리고 내린 레벨을 서버가 듣는다.
    void Report() noexcept {
        TestMessages up(types.allocator);
        bed.client.replication.Levels().SendReports(up, true);
        while (up.Count() != 0) {
            CHECK(bed.server.replication.Levels().ReadReport(
                      bed.connection, up.Front(), &bed.server.stats) == NetFrameOutcome::Accepted);
            up.Pop();
        }
    }

    void Point(ObjectHandle target) noexcept {
        bed.On<RpcCommands>(object.id)->SendPoint(WeakObjectRef<Object>(target), {}, {}, none);
        CHECK(bed.last.drop == NetRpcDrop::None);
    }

    RpcCommands& Theirs() noexcept {
        return bed.server.Get(object.root);
    }

    ReplicationTypes& types;
    DoorPlace there;
    DoorPlace here;
    RpcBed bed;
    RpcObject<RpcCommands> object;
    RootRef<ReplicatedWriter> door;
    RootRef<ReplicatedWriter> mine;
    SoftObjectRef<> none;
    NetServerLevelId level{};
    uint32 serial = 0; // 클라이언트의 레벨이다
};

TEST(NetRpcReferences_PlacedObjectsResolveInOpenLevels) {
    ReplicationTypes types;
    Doors doors(types);
    // 이름은 지어낼 수 있다. 이 연결이 올리지 않은 레벨의 것은 풀지 않는다.
    doors.Point(doors.mine.Handle());
    doors.bed.Exchange();
    CHECK((doors.Theirs().log.IsEmpty() && doors.there.finds != 0));
    CHECK(doors.bed.ReceiveDrops(NetRpcDrop::ArgUnresolved) == 1);

    doors.OpenLevel();
    doors.Point(doors.mine.Handle());
    doors.bed.Exchange();
    CHECK((doors.Theirs().log.Size() == 1 && doors.Theirs().target == doors.door.Handle()));

    // 레벨에 없는 것이라고 하면 풀지 않는다.
    doors.there.level = {};
    doors.Point(doors.mine.Handle());
    doors.bed.Exchange();
    doors.there.level = LevelKey;
    // 구성이 다르다.
    doors.here.name.layout += 1;
    doors.Point(doors.mine.Handle());
    doors.bed.Exchange();
    // 서버에 없다.
    doors.here.name = DoorName;
    doors.there.door = {};
    doors.Point(doors.mine.Handle());
    doors.bed.Exchange();
    doors.there.door = doors.door.Handle();
    CHECK(doors.bed.ReceiveDrops(NetRpcDrop::ArgUnresolved) == 4);

    // 클라이언트가 레벨을 내렸다.
    doors.bed.client.replication.Levels().Remove(doors.serial);
    doors.Report();
    doors.Point(doors.mine.Handle());
    doors.bed.Exchange();
    CHECK(doors.bed.ReceiveDrops(NetRpcDrop::ArgUnresolved) == 5);
    CHECK((doors.Theirs().log.Size() == 1 && doors.bed.violations == 0));
}

// 이름으로 가리킨 것이 서버에서는 복제하는 객체다. 그러면 이 연결에 보이는지를 따른다.
TEST(NetRpcReferences_NamesDoNotRevealHiddenObjects) {
    ReplicationTypes types;
    for (const bool visible : {true, false}) {
        Doors doors(types);
        doors.OpenLevel();
        const NetObjectId id = doors.bed.Register(
            doors.door.Handle(), {.owned = visible, .filter = NetObjectFilter::OwnerOnly});
        doors.bed.Sync();
        doors.Point(doors.mine.Handle());
        doors.bed.Exchange();
        CHECK(doors.Theirs().log.Size() == (visible ? 1 : 0));
        CHECK(doors.bed.ReceiveDrops(NetRpcDrop::ArgUnresolved) == (visible ? 0 : 1));
        doors.bed.server.replication.Unregister(id);
    }
}

// 받은 뒤 돌기 전에 없어진 것을 가리키면 부르지 않는다. 다른 것을 넘기지도 않는다.
TEST(NetRpcReferences_ObjectsMayGoBeforeTheRun) {
    ReplicationTypes types;
    Doors doors(types);
    doors.OpenLevel();
    auto other = doors.bed.Add<ReplicatedWriter>({.owned = false});
    const auto otherHere = doors.bed.client.replication.Store().Object(
        doors.bed.client.replication.StateOf(other.id, 0));
    doors.Point(doors.mine.Handle());
    doors.Point(otherHere);
    CHECK(doors.bed.Carry() == 1);
    CHECK(doors.bed.receiver.QueuedCount() == 2);
    doors.there.door = {};
    doors.bed.server.replication.Unregister(other.id);
    doors.bed.Run();
    CHECK((doors.Theirs().log.IsEmpty() && doors.bed.receiver.QueuedCount() == 0));
    CHECK(doors.bed.ReceiveDrops(NetRpcDrop::ArgUnresolved) == 2);

    // 범위에서만 나간 것은 그대로 간다. 보낼 때 알던 것이다.
    auto away = doors.bed.Add<ReplicatedWriter>({.filter = NetObjectFilter::OwnerOnly});
    doors.Point(doors.bed.client.replication.Store().Object(
        doors.bed.client.replication.StateOf(away.id, 0)));
    CHECK(doors.bed.Carry() == 1);
    doors.bed.Own(away.id, false);
    doors.bed.server.Pass();
    doors.bed.Run();
    CHECK((doors.Theirs().log.Size() == 1 && doors.Theirs().target == away.root.Handle()));
    CHECK(doors.bed.violations == 0);
}

// 이름을 지금 찾을 수 없으면 다음에 다시 한다.
TEST(NetRpcReferences_LookupsAreRetried) {
    ReplicationTypes types;
    Doors doors(types);
    doors.OpenLevel();
    // 보내는 쪽은 그 자리에서 버린다. 부른 쪽이 안다.
    doors.here.error = ErrorCode::OutOfMemory;
    doors.bed.On<RpcCommands>(doors.object.id)
        ->SendPoint(WeakObjectRef<Object>(doors.mine.Handle()), {}, {}, doors.none);
    CHECK(doors.bed.last.drop == NetRpcDrop::NoMemory);
    doors.here.error = ErrorCode::None;

    doors.Point(doors.mine.Handle());
    doors.there.error = ErrorCode::OutOfMemory;
    CHECK(doors.bed.Carry() == 1);
    CHECK((doors.bed.receiver.QueuedCount() == 0 && doors.bed.sender.PendingCalls() == 1));
    doors.there.error = ErrorCode::None;
    CHECK(doors.bed.Carry() == 1);
    CHECK(doors.bed.receiver.QueuedCount() == 1);
    doors.there.error = ErrorCode::OutOfMemory;
    doors.bed.Run();
    CHECK((doors.Theirs().log.IsEmpty() && doors.bed.receiver.QueuedCount() == 1));
    doors.there.error = ErrorCode::None;
    doors.bed.Run();
    CHECK((doors.Theirs().log.Size() == 1 && doors.Theirs().target == doors.door.Handle()));
}

// 이름표가 없는 서버도 상대의 것을 읽고 버린다.
TEST(NetRpcReferences_ServersWithoutPlacesDropNames) {
    ReplicationTypes types;
    DoorPlace here;
    RpcBed bed(types, {.clientPlaces = &here});
    const auto object = bed.Add<RpcCommands>();
    auto mine = bed.client.registry.NewObject<ReplicatedWriter>(
        bed.client.host.access, TypeIdOf<ReplicatedWriter>(), {}, {});
    REQUIRE(mine);
    here.door = mine.Value().Handle();
    const SoftObjectRef<> none(types.allocator);
    RpcCommands& commands = *bed.On<RpcCommands>(object.id);
    commands.SendPoint(WeakObjectRef<Object>(here.door), {}, {}, none);
    commands.SendStep(4);
    bed.Exchange();
    const RpcCommands& theirs = bed.server.Get(object.root);
    CHECK((theirs.log.Size() == 1 && theirs.log[0] == 4 && bed.violations == 0));
    CHECK(bed.ReceiveDrops(NetRpcDrop::ArgUnresolved) == 1);
}

// 클라이언트의 객체에서 서버의 번호를 찾는다.
TEST(NetRpcReferences_FindLiveKnowsOnlyReplicatedObjects) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    auto root = bed.server.Make<ReplicatedInventory>();
    auto part = bed.server.Make<ReplicatedWriter>();
    const NetBasePart base[] = {{.object = part.Handle()}};
    auto id = bed.server.replication.Register(
        {.root = root.Handle(), .subobjects = base, .owner = bed.connection}, bed.server.context);
    REQUIRE(id);
    bed.Sync();
    const NetClientReplication& here = bed.client.replication;
    const auto handleOf = [&](NetObjectId of, usize number) noexcept {
        return here.Store().Object(here.StateOf(of, number));
    };
    CHECK(here.FindLive({}).IsNull());
    CHECK(here.FindLive(bed.player.Handle()).IsNull()); // 서버의 것이다
    for (const usize number : {usize{0}, usize{1}}) {
        const ObjectHandle mine = handleOf(id.Value(), number);
        REQUIRE(!mine.IsNull());
        const NetObjectReference found = here.FindLive(mine);
        CHECK((found.object == id.Value() && found.part == number));
        CHECK(here.Find(found) == mine);
        const auto type = here.TypeOf(found);
        REQUIRE(type);
        CHECK(type->Type().Id() ==
              (number == 0 ? TypeIdOf<ReplicatedInventory>() : TypeIdOf<ReplicatedWriter>()));
    }

    CHECK(!here.TypeOf({.object = id.Value(), .part = 7}));
    CHECK(!here.TypeOf({}));
    ObjectHandle stale = handleOf(object.id, 0);
    ++stale.generation;
    CHECK(here.FindLive(stale).IsNull());

    // 끝난 것은 없는 것이다.
    const ObjectHandle gone = handleOf(id.Value(), 0);
    const ObjectHandle goneP = handleOf(id.Value(), 1);
    bed.server.replication.Unregister(id.Value());
    bed.Sync();
    CHECK((here.FindLive(gone).IsNull() && here.FindLive(goneP).IsNull()));
    CHECK(!here.TypeOf({.object = id.Value()}));
    CHECK(here.FindLive(handleOf(object.id, 0)).object == object.id);
}

} // namespace net_rpc_references_tests_file
} // namespace rocks::net::test
