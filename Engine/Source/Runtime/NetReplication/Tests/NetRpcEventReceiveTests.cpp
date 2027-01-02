#include "NetRpcEventTestSupport.h"

#include "../Private/NetRpcArguments.h"
#include "../Private/NetRpcInbox.h"
#include "../Private/NetStateWire.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/NFailAllocator.h>

// 클라이언트가 레코드에 붙어 온 RPC를 읽고 돌리는 규칙이다(Docs/Design/GameNetworking 6.19절의
// "RPC의 대기", 8.15절의 "받아서 돌리기").
namespace rocks::net::test {
namespace net_rpc_event_receive_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    for (usize at = 0; at < count; ++at) {
        bytes[at] = static_cast<uint8>(at * 7 + 1);
    }

    return bytes;
}

// 시작을 기다리는 객체의 것은 시작 처리 뒤에 돈다.
TEST(NetRpcInbox_WaitsForTheStart) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    bed.Client().host.playing = false;
    const auto object = bed.Add({.sync = false});
    bed.Pass();
    bed.Server(object).SendTell(1);
    bed.Server(object).SendTell(2);
    (void)bed.Sync();
    CHECK((bed.On(object) != nullptr && bed.HeardCount(object) == 0));
    CHECK(bed.Client().replication.WaitingRpcCount() == 2);
    CHECK(bed.Client().stats.Value(StatRpcQueueDepth) == 2.0);
    bed.Started();
    CHECK((bed.HeardCount(object) == 0 && bed.Client().replication.WaitingRpcCount() == 2));

    bed.Client().host.playing = true;
    bed.Started();
    CHECK((bed.Heard(object, 1, 2) && bed.Client().replication.WaitingRpcCount() == 0));
    // 시작한 객체의 것은 받은 자리에서 돈다.
    bed.Server(object).SendTell(3);
    (void)bed.Sync();
    CHECK(bed.Heard(object, 1, 3));
}

// 꺼진 채 첫 시작 처리를 지난 객체는 시작하지 않는다. 기다리지 않는다.
TEST(NetRpcInbox_DisabledObjectsDoNotWait) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    bed.Client().host.playing = false;
    const auto object = bed.Add();
    bed.Server(object).SendTell(1);
    (void)bed.Sync();
    CHECK(bed.HeardCount(object) == 0);
    bed.Client().host.waitsToStart = false;
    bed.Started();
    CHECK(bed.Heard(object, 1, 1));
    bed.Server(object).SendFlash(2);
    (void)bed.Sync();
    CHECK(bed.Heard(object, 1, 2));
}

// 시작했지만 외부 언어의 시작 함수가 아직 끝나지 않은 객체다. 끝날 때까지 기다린다.
TEST(NetRpcInbox_SuspendedStartsWait) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.Client().host.playing = true;
    bed.Client().host.startSuspended = true;
    bed.Server(object).SendTell(1);
    (void)bed.Sync();
    bed.Started();
    CHECK((bed.HeardCount(object) == 0 && bed.Client().replication.WaitingRpcCount() == 1));
    bed.Client().host.startSuspended = false;
    bed.Started();
    CHECK(bed.Heard(object, 1, 1));
}

// 비신뢰 RPC는 이번 프레임의 시작 처리까지만 기다린다.
TEST(NetRpcInbox_UnreliableOnesWaitOnce) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    bed.Client().host.playing = false;
    const auto object = bed.Add();
    bed.Server(object).SendFlash(1);
    bed.Server(object).SendTell(2);
    (void)bed.Sync();
    CHECK(bed.Client().replication.WaitingRpcCount() == 2);
    bed.Started();
    CHECK(bed.ReceiveDrops(NetRpcDrop::NotStarted) == 1);
    CHECK(bed.Client().replication.WaitingRpcCount() == 1);
    bed.Client().host.playing = true;
    bed.Started();
    CHECK(bed.Heard(object, 2, 1));

    // 시작 처리가 오지 않아도 끝없이 쌓이지 않는다.
    bed.Client().host.playing = false;
    for (usize call = 0; call < NetRpcInbox::MaxUnreliable + 5; ++call) {
        bed.Server(object).SendFlash(static_cast<int32>(call));
        (void)bed.Sync();
    }

    CHECK(bed.Client().replication.WaitingRpcCount() == NetRpcInbox::MaxUnreliable);
    CHECK(bed.ReceiveDrops(NetRpcDrop::NotStarted) == 1 + 5);
}

// 이미 받았다고 알린 것을 버릴 수 없으므로 접속이 이어질 수 없다.
TEST(NetRpcInbox_TooManyWaitingCallsEndTheConnection) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    bed.Client().host.playing = false;
    const auto object = bed.Add();
    const auto other = bed.Add();
    for (usize call = 0; call < NetRpcInbox::MaxQueuedCalls; ++call) {
        bed.Server(object).SendTell(static_cast<int32>(call));
        if (call % 100 == 99) {
            bed.Drain();
        }
    }

    bed.Drain();
    bed.Server(other).SendTell(1);
    (void)bed.Sync();
    CHECK((!bed.Client().replication.HasRpcOverflow() && logs.errors == 0));
    CHECK(bed.Client().replication.WaitingRpcCount() == NetRpcInbox::MaxQueuedCalls + 1);
    bed.Server(object).SendTell(1);
    (void)bed.Sync();
    CHECK((bed.Client().replication.HasRpcOverflow() && logs.errors == 1));
    CHECK(bed.Client().replication.WaitingRpcCount() == 0);
    CHECK(bed.ReceiveDrops(NetRpcDrop::Disconnected) == NetRpcInbox::MaxQueuedCalls + 2);

    // 앞의 것을 잃었으므로 이제 아무것도 돌리지 않는다.
    bed.Client().host.playing = true;
    bed.Server(other).SendTell(2);
    (void)bed.Sync();
    bed.Started();
    CHECK((bed.HeardCount(object) == 0 && bed.HeardCount(other) == 0));
    CHECK(logs.errors == 1);
    bed.Client().replication.Clear(bed.Client().context);
    CHECK(!bed.Client().replication.HasRpcOverflow());
}

// 짧은 인자가 큰 배열로 풀린다. 풀어 놓은 크기로 센다.
TEST(NetRpcInbox_CountsUnpackedArguments) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    bed.Client().host.playing = false;
    const auto object = bed.Add();
    Array<WeakObjectRef<Object>> nulls(types.allocator);
    REQUIRE(nulls.TryResize(200));
    uint32 calls = 0;
    while (!bed.Client().replication.HasRpcOverflow() && calls < NetRpcInbox::MaxQueuedCalls) {
        bed.Server(object).SendGather(nulls);
        (void)bed.Sync();
        ++calls;
    }

    CHECK((calls < NetRpcInbox::MaxQueuedCalls / 4 && calls > 8 && logs.errors == 1));
}

// 떼어 낸 객체는 기다리던 RPC가 돈 뒤에 놓는다.
TEST(NetRpcInbox_DetachingWaitsForTheCalls) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    bed.Client().host.playing = false;
    const auto object = bed.Add();
    RpcEvents* mine = bed.On(object);
    REQUIRE(mine != nullptr);
    bed.Server(object).SendTell(1);
    (void)bed.Sync();
    bed.server.replication.StopReplication(object.id, bed.server.context);
    (void)bed.Sync();
    CHECK((bed.Client().host.detached == 0 && mine->log.IsEmpty()));
    CHECK(bed.Client().replication.ApplyPending(bed.Client().context, bed.now) == 1);
    bed.Client().host.playing = true;
    mine->hook = [](RpcEvents&, int32, void* user) noexcept {
        CHECK(static_cast<RpcEventBed*>(user)->Client().host.detached == 0);
    };
    mine->hookUser = &bed;
    bed.Started();
    CHECK((bed.Client().host.detached == 1 && mine->log.Size() == 1));
    CHECK(bed.Client().replication.ObjectCount() == 0);

    // 비우면 남은 것을 버리고 놓는다.
    bed.Client().host.playing = false;
    const auto second = bed.Add();
    bed.Server(second).SendTell(1);
    (void)bed.Sync();
    bed.server.replication.StopReplication(second.id, bed.server.context);
    (void)bed.Sync();
    bed.Client().replication.Clear(bed.Client().context);
    CHECK((bed.Client().host.detached == 2 && bed.ReceiveDrops(NetRpcDrop::Disconnected) == 1));
}

// 받은 뒤 이쪽의 게임이 객체를 없앴다. 서버가 없앤 것은 NetRpcDestroy_*가 본다.
TEST(NetRpcInbox_GoneObjectsDropTheirs) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    bed.Client().host.playing = false;
    const auto object = bed.Add();
    const auto kept = bed.Add();
    bed.Server(object).SendTell(1);
    bed.Server(kept).SendTell(1);
    bed.Server(object).SendFlash(2);
    (void)bed.Sync();
    CHECK(bed.Client().replication.WaitingRpcCount() == 3);
    bed.Client().host.Lose(bed.Client().replication.Find(object.id));
    bed.Client().host.playing = true;
    bed.Started();
    CHECK(bed.ReceiveDrops(NetRpcDrop::NoObject) == 2);
    CHECK((bed.Heard(kept, 1, 1) && bed.Client().replication.WaitingRpcCount() == 0));
}

// 만들지 못해 버린 객체의 것은 버린다. 접속은 이어진다.
TEST(NetRpcInbox_ObjectsThatWereGivenUpDropTheirs) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    bed.Client().host.finishError = ErrorCode::InvalidArgument;
    const auto object = bed.Add({.sync = false});
    bed.Pass();
    bed.Server(object).SendTell(1);
    (void)bed.Sync();
    CHECK((bed.Client().host.givenUp == 1 && bed.ReceiveDrops(NetRpcDrop::NoObject) == 1));
    bed.Server(object).SendTell(2);
    (void)bed.Sync();
    CHECK(bed.ReceiveDrops(NetRpcDrop::NoObject) == 2);
    CHECK(bed.Client().replication.WaitingRpcCount() == 0);
}

// 본문은 받은 자리에서 다른 RPC를 부르거나 받은 객체를 볼 수 있다. 받는 함수는 부르지 못한다.
TEST(NetRpcInbox_BodiesSeeTheirContext) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    struct Seen {
        const ObjectRegistry* registry = nullptr;
        uint64 tick = 0;
        uint32 count = 0;
    } seen{.registry = &bed.Client().registry};
    RpcEvents* mine = bed.On(object);
    mine->hookUser = &seen;
    mine->hook = [](RpcEvents&, int32, void* user) noexcept {
        auto& out = *static_cast<Seen*>(user);
        const auto* call = rocks::detail::RpcScope::Current();
        REQUIRE(call != nullptr);
        CHECK((call->fromNetwork && call->registry == out.registry));
        CHECK((call->target == RpcTarget::AllClients && call->connection == 0));
        CHECK(call->caller.IsNull());
        CHECK(call->time == RpcTime::At(call->serverTick));
        out.tick = call->serverTick;
        ++out.count;
    };
    bed.Server(object).SendTell(1);
    (void)bed.Sync();
    CHECK((seen.count == 1 && seen.tick == bed.server.tick));

    // 기다린 것은 보낸 때의 tick을 적는다.
    bed.Client().host.playing = false;
    bed.Server(object).SendTell(2);
    (void)bed.Sync();
    const uint64 sent = bed.server.tick;
    (void)bed.Sync();
    bed.Client().host.playing = true;
    bed.Started();
    CHECK((seen.count == 2 && seen.tick == sent && bed.server.tick > sent));
    CHECK(rocks::detail::RpcScope::Current() == nullptr);
}

TEST(NetRpcInbox_EndingDropsTheRest) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    bed.Client().host.playing = false;
    const auto object = bed.Add();
    bed.Server(object).SendTell(1);
    (void)bed.Sync();
    bed.Client().replication.EndRpcs(bed.Client().context, NetRpcDrop::Disconnected);
    CHECK(bed.ReceiveDrops(NetRpcDrop::Disconnected) == 1);
    bed.Client().host.playing = true;
    bed.Server(object).SendTell(2);
    (void)bed.Sync();
    bed.Started();
    CHECK((bed.HeardCount(object) == 0 && bed.ReceiveDrops(NetRpcDrop::Disconnected) == 2));
    CHECK(!bed.Client().replication.HasRpcOverflow());
}

// 본문이 접속을 끝내면 함께 온 나머지도 돌지 않는다.
TEST(NetRpcInbox_ABodyCanEndTheRest) {
    ReplicationTypes types;
    for (const bool waits : {false, true}) {
        RpcEventBed bed(types);
        bed.Client().host.playing = !waits;
        const auto object = bed.Add();
        const auto other = bed.Add();
        bed.Server(object).SendTell(1);
        bed.Server(object).SendTell(2);
        bed.Server(other).SendTell(1);
        RpcEvents* mine = bed.On(object);
        mine->hookUser = &bed;
        mine->hook = [](RpcEvents&, int32, void* user) noexcept {
            ClientSide& client = static_cast<RpcEventBed*>(user)->Client();
            client.replication.EndRpcs(client.context, NetRpcDrop::Disconnected);
        };
        (void)bed.Sync();
        bed.Client().host.playing = true;
        bed.Started();
        CHECK((bed.Heard(object, 1, 1) && bed.HeardCount(other) == 0));
        CHECK(bed.ReceiveDrops(NetRpcDrop::Disconnected) == 2);
        CHECK((bed.Client().replication.WaitingRpcCount() == 0 && bed.IsBalanced()));
    }
}

// 인자가 가리키는 것을 이쪽의 것으로 바꾼다. 없으면 null이고 그래도 돈다.
TEST(NetRpcInbox_ArgumentsReferToTheirs) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    const auto other = bed.Add();
    auto unknown = bed.server.Make<RpcEvents>();
    const auto name = types.names.TryIntern("Doorway");
    REQUIRE(name);
    SoftObjectRef<> icon(types.allocator);
    const SoftObjectRef<> none(types.allocator);
    const auto type = ClassRef<ReplicatedModel>::Of<ReplicatedModel>();
    bed.Server(object).SendShow(WeakObjectRef<Object>(other.root.Handle()), name.Value(), type,
                                icon);
    (void)bed.Sync();
    RpcEvents* mine = bed.On(object);
    REQUIRE(mine->log.Size() == 1);
    CHECK(mine->target == bed.Client().replication.Find(other.id));
    CHECK((mine->label == name.Value() && mine->kind == type && !mine->failed));
    CHECK(bed.Got(StatRpcUnresolvedArg) == 0);

    // 서버가 복제하지 않는 것이다.
    bed.Server(object).SendShow(WeakObjectRef<Object>(unknown.Handle()), {}, {}, none);
    (void)bed.Sync();
    CHECK((mine->log.Size() == 2 && mine->target.IsNull() && mine->label == Name()));

    // 이쪽에는 없는 번호다.
    const auto hidden = bed.Add({.filter = NetObjectFilter::OwnerOnly});
    bed.Server(object).SendShow(WeakObjectRef<Object>(hidden.root.Handle()), {}, {}, none);
    (void)bed.Sync();
    CHECK((mine->log.Size() == 3 && mine->target.IsNull()));
    CHECK(bed.Got(StatRpcUnresolvedArg) == 1);
}

// 기다리는 사이에 온 객체를 돌 때 찾는다.
TEST(NetRpcInbox_ArgumentsAreResolvedWhenTheyRun) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    bed.Client().host.playing = false;
    const auto object = bed.Add();
    const auto late = bed.Add({.filter = NetObjectFilter::OwnerOnly});
    const SoftObjectRef<> none(types.allocator);
    bed.Server(object).SendShow(WeakObjectRef<Object>(late.root.Handle()), {}, {}, none);
    (void)bed.Sync();
    CHECK(bed.On(late) == nullptr);
    CHECK(bed.server.replication.SetOwner(late.id, bed.Connection()));
    (void)bed.Sync();
    bed.Client().host.playing = true;
    bed.Started();
    CHECK((bed.HeardCount(object) == 1 && bed.On(late) != nullptr));
    CHECK(bed.On(object)->target == bed.Client().replication.Find(late.id));
}

// 할당마다 실패시킨다. 신뢰 RPC는 하나도 잃지 않고 순서대로 한 번씩 돈다.
TEST(NetRpcInbox_ReadingRetriesWithoutMemory) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    for (const bool fresh : {true, false}) {
        uint32 failures = 0;
        bool finished = false;
        for (uint64 attempt = 1; !finished && attempt < 400; ++attempt) {
            RpcEventBed bed(types);
            const auto object = bed.Add({.sync = !fresh});
            bed.Pass();
            // 뒤의 것이 먼저 와서 붙잡는 길도 지난다.
            TestPacket packets[3];
            for (TestPacket& packet : packets) {
                bed.Server(object).SendLoad(BytesOf(types.allocator, 60));
                bed.Server(object).SendFlash(7);
                bed.Pass();
                bed.Write(packet);
            }

            const uint32 order[] = {0, 2};
            ErrorCode outcome[3]{};
            failing.FailOnAttempt(attempt);
            for (const uint32 at : order) {
                outcome[at] = bed.Read(packets[at]);
            }

            finished = failing.Attempts() < attempt;
            failing.DisableFailure();
            failures += finished ? 0 : 1;
            bed.Resolve(packets[1], false);
            for (const uint32 at : order) {
                CHECK((outcome[at] == ErrorCode::None || outcome[at] == ErrorCode::OutOfMemory));
                bed.Resolve(packets[at], outcome[at] == ErrorCode::None);
            }

            CHECK(bed.IsBalanced());
            (void)bed.Sync();
            (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
            bed.Started();
            REQUIRE(bed.On(object) != nullptr);
            usize reliable = 0;
            for (const int32 value : bed.On(object)->log) {
                reliable += value == 60 ? 1 : 0;
            }

            CHECK((reliable == 3 && bed.Client().replication.WaitingRpcCount() == 0));
            CHECK(bed.Sent(StatRpcConfirmed) == 3);
        }

        CHECK((finished && failures >= 6));
    }
}

TEST(NetRpcInbox_RunningRetriesWithoutMemory) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    uint32 failures = 0;
    uint32 postponed = 0;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 60; ++attempt) {
        RpcEventBed bed(types);
        bed.Client().host.playing = false;
        const auto object = bed.Add();
        bed.Server(object).SendLoad(BytesOf(types.allocator, 60));
        bed.Server(object).SendTell(1);
        bed.Server(object).SendFlash(2);
        (void)bed.Sync();
        bed.Client().host.playing = true;
        failing.FailOnAttempt(attempt);
        bed.Started();
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        failures += finished ? 0 : 1;
        postponed += bed.Client().replication.WaitingRpcCount() != 0 ? 1 : 0;
        CHECK(bed.IsBalanced());
        bed.Started();
        const uint64 lost = bed.ReceiveDrops(NetRpcDrop::NoMemory);
        const RpcEvents& mine = *bed.On(object);
        CHECK((bed.Client().replication.WaitingRpcCount() == 0 && mine.log.Size() == 3 - lost));
        int32 last = 0;
        uint32 reliable = 0;
        for (const int32 value : mine.log) {
            if (value != 2) {
                CHECK((reliable != 0 || value == 60));
                last = value;
                ++reliable;
            }
        }

        CHECK((reliable == 2 && last == 1));
    }

    CHECK((finished && failures >= 2 && postponed >= 1));
}

// 손으로 쓴 RPC 하나를 객체의 갱신 레코드에 붙여 읽힌다.
template <class Rpcs>
ErrorCode Forge(RpcEventBed& bed, NetObjectId id, Rpcs&& rpcs) noexcept {
    uint8 body[1200]{};
    NetPacketWriter packet(Span<uint8>(body), 16);
    NetBitWriter& bits = packet.BeginFrame(NetFrameKind::State);
    WriteStateHeader(bits, {.revision = bed.Client().replication.LastRevision() + 1,
                            .serverTick = 9,
                            .indexBits = bed.Client().replication.IndexBits()});
    bits.WriteBits(static_cast<uint8>(NetRecordKind::Update), NetRecordKindBits);
    bits.WriteBits(id.Index(), bed.Client().replication.IndexBits());
    bits.WriteBool(false); // 역할과 구성은 그대로다
    WriteFieldMask(bits, NetFieldMask{}, 1);
    rpcs(bits);
    bits.WriteBool(false);
    CHECK(packet.EndFrame());
    return ReadPacket(bed.Client(), packet.Body());
}

uint8 NumberOf(ReplicationTypes& types, StringView name) noexcept {
    const Span<const NetRpcSchema> rpcs =
        types.table.At(types.table.Find(TypeIdOf<RpcEvents>()))->Rpcs();
    for (usize at = 0; at < rpcs.Size(); ++at) {
        if (rpcs[at].FullName().EndsWith(name)) {
            return static_cast<uint8>(at);
        }
    }

    CHECK(false);
    return 0;
}

// 정수 하나를 받는 RPC의 인자다.
class NumberArgument {
public:
    NumberArgument(ReplicationTypes& types, uint8 rpc, int32 value) noexcept {
        const NetTypeSchema& type = *types.table.At(types.table.Find(TypeIdOf<RpcEvents>()));
        const void* const values[] = {&value};
        StringView failed;
        CHECK(arguments_.TryCapture(type.Rpcs()[rpc], values, {}, failed));
        uint8 bytes[32]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        Write(writer);
        length_ = static_cast<uint32>(writer.BitPosition());
    }

    void Write(NetBitWriter& writer) const noexcept {
        arguments_.Write(writer, {});
    }

    uint32 Length() const noexcept {
        return length_;
    }

private:
    NetRpcArguments arguments_;
    uint32 length_ = 0;
};

TEST(NetRpcInbox_WrongRecordsAreRejected) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    const uint8 tell = NumberOf(types, "::Tell");
    const uint8 flash = NumberOf(types, "::Flash");
    const NumberArgument value(types, tell, 5);
    const auto send = [&](const NetRpcItem& item) noexcept {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        const ErrorCode error = Forge(bed, object.id, [&](NetBitWriter& bits) noexcept {
            WriteRecordRpc(bits, item);
            value.Write(bits);
        });
        // 거절한 레코드의 것은 하나도 돌지 않는다.
        CHECK((error == ErrorCode::None) == (bed.Got(StatRpcReceived) == 1));
        bed.Started();
        CHECK(bed.HeardCount(object) == (error == ErrorCode::None ? 1 : 0));
        return error;
    };
    const NetRpcItem good{.reliable = true, .number = tell, .length = value.Length()};
    CHECK(send(good) == ErrorCode::None);

    NetRpcItem item = good;
    item.number = 200;
    CHECK(send(item) == ErrorCode::CorruptData);
    item.number = NumberOf(types, "::Ask"); // 서버만 돌리는 것이다
    CHECK(send(item) == ErrorCode::CorruptData);
    item.number = flash; // 비신뢰인데 신뢰로 왔다
    CHECK(send(item) == ErrorCode::CorruptData);
    item.reliable = false;
    CHECK(send(item) == ErrorCode::None);
    item.number = tell;
    CHECK(send(item) == ErrorCode::CorruptData);
    // 인자와 길이가 다르다.
    item = good;
    --item.length;
    CHECK(send(item) == ErrorCode::CorruptData);
    item.length += 2;
    CHECK(send(item) == ErrorCode::CorruptData);
    // 패킷보다 길다.
    item.length = 9'000;
    CHECK(send(item) == ErrorCode::CorruptData);

    // 모르는 부분의 것은 읽지 않고 건너뛴다. 뒤의 것은 돈다.
    RpcEventBed bed(types);
    const auto object = bed.Add();
    CHECK(Forge(bed, object.id, [&](NetBitWriter& bits) noexcept {
              NetRpcItem lost = good;
              lost.part = 5;
              lost.length = 9;
              lost.number = 77;
              WriteRecordRpc(bits, lost);
              bits.WriteBits(0, 9);
              NetRpcItem next = good;
              next.sequence = 1;
              WriteRecordRpc(bits, next);
              value.Write(bits);
          }) == ErrorCode::None);
    CHECK((bed.ReceiveDrops(NetRpcDrop::NoObject) == 1 && bed.Heard(object, 5, 1)));

    // 읽을 때 지난 순번이던 것은 앞 항목이 돈 뒤에도 지난 순번이다.
    RpcEventBed wrapped(types);
    const auto turned = wrapped.Add();
    CHECK(Forge(wrapped, turned.id, [&](NetBitWriter& bits) noexcept {
              for (const uint16 sequence : {uint16{0}, uint16{32}}) {
                  NetRpcItem next = good;
                  next.sequence = sequence;
                  WriteRecordRpc(bits, next);
                  value.Write(bits);
              }
          }) == ErrorCode::None);
    CHECK((wrapped.Heard(turned, 5, 1) && wrapped.Got(StatRpcDuplicate) == 1));
    CHECK((wrapped.IsBalanced() && wrapped.Client().replication.WaitingRpcCount() == 0));

    // 창보다 많은 신뢰 RPC와 상한보다 많은 비신뢰 RPC다.
    for (const bool reliable : {true, false}) {
        const uint32 limit =
            reliable ? NetRpcWindow : static_cast<uint32>(NetRpcOutbox::MaxUnreliable);
        for (const uint32 count : {limit, limit + 1}) {
            RpcEventBed full(types);
            const auto target = full.Add();
            const ErrorCode error = Forge(full, target.id, [&](NetBitWriter& bits) noexcept {
                for (uint32 at = 0; at < count; ++at) {
                    WriteRecordRpc(bits, {.reliable = reliable,
                                          .sequence = static_cast<uint16>(at),
                                          .number = reliable ? tell : flash,
                                          .length = value.Length()});
                    value.Write(bits);
                }
            });
            CHECK(error == (count == limit ? ErrorCode::None : ErrorCode::CorruptData));
            CHECK(full.HeardCount(target) == (count == limit ? count : 0));
        }
    }

    CHECK(logs.errors != 0);
}

// 바뀐 bit를 읽어도 넘치지 않고 셈이 맞다.
TEST(NetRpcInbox_ChangedBitsAreHarmless) {
    ReplicationTypes types;
    RandomStream random(0x4556'4e54);
    LogCounter logs(types.allocator);
    uint32 rejected = 0;
    uint32 accepted = 0;
    for (uint32 round = 0; round < 400; ++round) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        const SoftObjectRef<> none(types.allocator);
        bed.Server(object).SendTell(1);
        bed.Server(object).SendShow(WeakObjectRef<Object>(object.root.Handle()), {}, {}, none);
        bed.Server(object).SendLoad(BytesOf(types.allocator, 20));
        bed.Server(object).SendFlash(2);
        bed.Pass();
        TestPacket packet;
        bed.Write(packet);
        for (uint32 flips = 1 + random.NextUInt32Below(3); flips != 0; --flips) {
            // 앞의 frame과 State의 머리는 둔다.
            const uint32 skipped = static_cast<uint32>(TestLeadingBytes) + 12;
            const uint32 at =
                skipped + random.NextUInt32Below(static_cast<uint32>(packet.bytes) - skipped);
            packet.body[at] ^= static_cast<uint8>(1u << random.NextUInt32Below(8));
        }

        const ErrorCode error = bed.Read(packet);
        ++(error == ErrorCode::None ? accepted : rejected);
        CHECK(bed.IsBalanced());
        bed.Started();
        CHECK((bed.IsBalanced() && bed.Client().replication.WaitingRpcCount() <= 4));
    }

    CHECK((rejected > 50 && accepted > 20));
}

} // namespace net_rpc_event_receive_tests_file
} // namespace rocks::net::test
