#include "NetLevelTestSupport.h"
#include "NetRpcTextTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 신뢰 RPC가 무엇을 기다리는지 까닭마다 본다(Docs/Design/GameNetworking 8.19절의 NetRpcWait).
namespace rocks::net::test {
namespace net_rpc_wait_tests_file {

using namespace reflection_fixture;
using namespace rpc_text;
using rocks::test::NFailAllocator;

constexpr usize FullPacket = TestLeadingBytes + 3 + NetGuaranteedContentBytes;

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    return bytes;
}

// 생성이 확정되기 전의 큰 인자와, 그 뒤에 차례를 기다리는 것이다.
TEST(NetRpcWaits_LargeCallsWaitForTheObjectAndTheirTurn) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add({.sync = false});
    bed.Pass();
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
    CHECK(bed.last.drop == NetRpcDrop::None);
    bed.Pass();
    TestPacket creation;
    bed.Write(creation);
    CHECK(ServerText(bed, object.id)
              .Has("0 RpcEvents::Load (waits until the other side has the object), 1 "
                   "RpcEvents::Load (behind the one before)"));
    CHECK(bed.Read(creation) == ErrorCode::None);
    bed.Resolve(creation, true);
    bed.Pass();
    CHECK(ServerText(bed, object.id)
              .Has("0 RpcEvents::Load (waits for its turn among the large messages), 1 "
                   "RpcEvents::Load (behind the one before)"));
}

// 레벨에 놓인 객체의 번호가 도착했는지 아직 모른다. 그동안에는 아무 레코드도 가지 않는다.
TEST(NetRpcWaits_PlacedObjectsWaitForTheirNumber) {
    ReplicationTypes types;
    LevelRig rig(types, {.maxObjects = 6});
    NetServerReplication& server = rig.server.replication;
    server.Rpcs().Configure({}, &rig.server.stats);
    const auto part = rig.server.Make<RpcEvents>();
    (void)rig.Open(1);
    const NetObjectId id = rig.IdOf(1, 1);
    CHECK(server.AddSubobject(id, part.Handle(), rig.server.context));
    CHECK(rig.Load(1) != 0);
    rig.Report();
    while (rig.HearReport()) {
    }

    rig.Speak();
    CHECK(rig.RecordOf(id) == NetRecordState::Binding);
    const int32 value = 1;
    const void* const arguments[] = {&value};
    CHECK(server.Rpcs().Submit(part.Handle(), 0, arguments, 0).drop == NetRpcDrop::None);
    const auto text = [&]() noexcept {
        Text out;
        CHECK(server.DescribeObject(id, {}, rig.server.context, out.out));
        return out;
    };
    CHECK(text().Has("0 RpcEvents::Tell (waits until the other side has the object)"));
    rig.Exchange();
    CHECK(text().Has("next 1, nothing"));
}

// 범위에서 나간 뒤 잃은 것은 버리지만, 그 순번은 다시 들어올 때 간다.
TEST(NetRpcWaits_PausedObjectsKeepTheSequence) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly, .keep = true});
    TestPacket flying;
    bed.Server(object).SendTell(1);
    bed.Pass();
    bed.Write(flying);
    CHECK(bed.server.replication.SetOwner(object.id, 0));
    CHECK(ServerText(bed, object.id).Has("0 RpcEvents::Tell (sent, not confirmed)"));
    bed.Resolve(flying, false);
    CHECK(ServerText(bed, object.id).Has("0 given up (waits until the object is in scope again)"));
    CHECK(bed.server.replication.SetOwner(object.id, bed.Connection()));
    CHECK(ServerText(bed, object.id).Has("0 given up (waits for room in a packet)"));
    (void)bed.Sync();
    CHECK(ServerText(bed, object.id).Has("next 1, nothing"));
}

TEST(NetRpcWaits_BlockedObjectsSaySo) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    auto root = bed.server.Make<ReplicatedInventory>();
    auto part = bed.server.Make<RpcEvents>();
    const NetObjectId id = bed.Register(root.Handle(), {});
    CHECK(bed.server.replication.AddSubobject(id, part.Handle(), bed.server.context));
    (void)bed.Sync();
    bed.server.Get(part).SendTell(1);
    bed.Pass();
    TestPacket flying;
    bed.Write(flying);
    for (int32 value = 0; value < 900; ++value) {
        REQUIRE(bed.server.Get(root).order.TryPushBack(value));
    }

    bed.server.Mark(root.Handle(), "order");
    bed.Pass();
    TestPacket packet;
    bed.Write(packet, 0, NetMaxBodyBytes);
    TestMessages messages(types.allocator);
    messages.failure = ErrorCode::InvalidArgument;
    CHECK(bed.server.replication.SendLargeRecords(bed.Connection(), messages, bed.server.context) ==
          0);
    CHECK(logs.errors == 1);
    bed.Resolve(flying, false);
    CHECK(ServerText(bed, id).Has("0 given up (the object is too large to send)"));

    bed.server.Get(root).order.Clear();
    bed.server.Mark(root.Handle(), "order");
    (void)bed.Sync(NetMaxBodyBytes);
    bed.Drain();
    CHECK(ServerText(bed, id).Has("next 1, nothing"));
}

// 앞의 패킷이 확정될 때까지 레코드에 자리가 없는 것이다.
TEST(NetRpcWaits_EarlierPacketsSettleFirst) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    Array<RootRef<RpcEvents>> parts(types.allocator);
    for (usize at = 0; at < 60; ++at) {
        CHECK(parts.TryPushBack(bed.server.Make<RpcEvents>()));
        CHECK(
            bed.server.replication.AddSubobject(object.id, parts[at].Handle(), bed.server.context));
    }

    bed.Pass();
    TestPacket structure;
    bed.Write(structure, 0, FullPacket);
    bed.Server(object).SendLoad(BytesOf(types.allocator, 1'000));
    bed.Pass();
    TestPacket none;
    bed.Write(none, 0, FullPacket);
    CHECK(none.bytes == 0);
    CHECK(ServerText(bed, object.id)
              .Has("0 RpcEvents::Load (waits until packets sent before it are confirmed or lost)"));
    CHECK(bed.Read(structure) == ErrorCode::None);
    bed.Resolve(structure, true);
    bed.Drain(0, FullPacket);
    CHECK((bed.HeardCount(object) == 1 && ServerText(bed, object.id).Has("next 1, nothing")));
}

TEST(NetRpcWaits_ClientLargeCallsTakeTurns) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    const Array<uint8> bytes = BytesOf(types.allocator, 1'500);
    mine.SendUpload(bytes);
    CHECK(bed.last.drop == NetRpcDrop::None);
    mine.SendUpload(bytes);
    CHECK(bed.last.drop == NetRpcDrop::None);
    mine.SendStep(1);
    Text text;
    CHECK(bed.sender.DescribeStream(object.id, bed.now, text.out));
    CHECK(text.Has("0 RpcCommands::Upload (waits for its turn among the large messages), 1 "
                   "RpcCommands::Upload (behind the one before), 2 RpcCommands::Step (waits for "
                   "room in a packet)"));
}

// 돌 때 메모리가 모자라 남긴 것이다. 두 쪽의 받는 줄이 모두 그렇게 말한다.
TEST(NetRpcWaits_ShortMemoryIsNamed) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    constexpr StringView Memory = "(waits for memory)";
    uint32 told = 0;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 60; ++attempt) {
        RpcEventBed bed(types);
        bed.Client().host.playing = false;
        const auto object = bed.Add();
        bed.Server(object).SendLoad(BytesOf(types.allocator, 60));
        (void)bed.Sync();
        bed.Client().host.playing = true;
        failing.FailOnAttempt(attempt);
        bed.Started();
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        const bool kept = bed.Client().replication.WaitingRpcCount() != 0;
        const bool named = ClientText(bed.Client(), object.id, bed.now).Has(Memory);
        CHECK(named == kept);
        told += named ? 1 : 0;
        bed.Started();
        CHECK(!ClientText(bed.Client(), object.id, bed.now).Has(Memory));
    }

    CHECK((finished && told != 0));
    told = 0;
    finished = false;
    for (uint64 attempt = 1; !finished && attempt < 60; ++attempt) {
        RpcBed bed(types);
        const auto object = bed.Add<RpcCommands>();
        bed.On<RpcCommands>(object.id)->SendUpload(BytesOf(types.allocator, 60));
        (void)bed.Carry();
        failing.FailOnAttempt(attempt);
        bed.Run();
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        const auto named = [&]() noexcept {
            Text text;
            CHECK(bed.receiver.DescribeStream(object.id, {}, text.out));
            return text.Has(Memory);
        };
        CHECK(named() == (bed.receiver.QueuedCount() != 0));
        told += named() ? 1 : 0;
        bed.Run();
        CHECK(!named());
    }

    CHECK((finished && told != 0));
}

// 글을 만들다 메모리가 모자라면 그렇다고 답하고, 아무것도 바꾸지 않는다.
TEST(NetRpcWaits_AsksMayFailForMemory) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    for (int32 value = 0; value < 12; ++value) {
        bed.Server(object).SendTell(value);
    }

    const NetSchemaTable& table = bed.server.replication.Table();
    const Guid tell = table.At(table.Find(TypeIdOf<RpcEvents>()))->Rpcs()[0].function->id;
    const Text whole = ServerText(bed, object.id);
    const auto fails = [&](auto&& ask) noexcept {
        uint32 failures = 0;
        for (uint64 attempt = 1; attempt < 100; ++attempt) {
            StringBuilder<1> text(NetAllocator());
            failing.FailOnAttempt(attempt);
            const auto asked = ask(text);
            const bool finished = failing.Attempts() < attempt;
            failing.DisableFailure();
            if (finished) {
                CHECK(asked);
                return failures;
            }

            failures += !asked && asked.Error() == ErrorCode::OutOfMemory ? 1 : 0;
        }

        return uint32{0};
    };
    CHECK(fails([&](StringBuilderBase& out) noexcept {
              return bed.server.replication.DescribeObject(object.id, {}, bed.server.context, out);
          }) != 0);
    CHECK(fails([&](StringBuilderBase& out) noexcept {
              return bed.Rpcs().DescribeWaiting(tell, {}, out);
          }) != 0);
    CHECK(fails([&](StringBuilderBase& out) noexcept {
              return bed.server.replication.RpcMeter().Describe({}, out, nullptr, nullptr);
          }) != 0);
    CHECK(ServerText(bed, object.id).out.View() == whole.out.View());
    bed.Drain();
    CHECK(bed.HeardCount(object) == 12);
}

} // namespace net_rpc_wait_tests_file
} // namespace rocks::net::test
