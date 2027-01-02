#include "NetRpcEventTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetTransport/NetPacketWriter.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>

// 한 패킷에 들어가지 않는 RPC와 레코드가 메시지의 자리를 나눠 쓴다(Docs/Design/GameNetworking
// 8.17절). 어느 쪽이 이어져도 다른 쪽이 굶지 않는다.
namespace rocks::net::test {
namespace net_large_turn_tests_file {

using namespace reflection_fixture;

constexpr usize FullPacket = TestLeadingBytes + 3 + NetGuaranteedContentBytes;

// 가는 중인 메시지의 byte가 capacity까지인 연결이다.
class Budget final : public NetMessageSender {
public:
    Budget(TestMessages& messages, usize capacity) noexcept
        : capacity(capacity), messages_(&messages) {
    }

    Result<uint32> TrySendMessage(Span<const uint8> message,
                                  const NetMessageOptions& options) noexcept override {
        auto sent = messages_->TrySendMessage(message, options);
        CHECK((sent && used + message.Size() <= capacity));
        used += message.Size();
        largest = message.Size() > largest ? message.Size() : largest;
        return sent;
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return {.now = capacity > used ? capacity - used : 0,
                .largest = NetMaxReliableMessageBytes};
    }

    bool Deliver(RpcEventBed& bed) noexcept {
        const usize bytes = messages_->Front().Size();
        const bool read = messages_->DeliverNext(bed.server, bed.Client(), bed.Connection());
        used -= read ? bytes : 0;
        return read;
    }

    usize capacity;
    usize used = 0;
    usize largest = 0;

private:
    TestMessages* messages_;
};

// 바꿀 때마다 모두 다시 나가는 목록을 가진 객체다.
struct Heavy {
    explicit Heavy(RpcEventBed& bed) noexcept : root(bed.server.Make<ReplicatedInventory>()) {
        id = bed.Register(root.Handle(), {});
    }

    void Change(RpcEventBed& bed) noexcept {
        auto& order = bed.server.Get(root).order;
        if (order.Size() == Count) {
            CHECK(order.TryPopBack());
        }

        do {
            CHECK(order.TryInsert(value++ % 1'000, 0));
        } while (order.Size() < Count);
    }

    static constexpr usize Count = 500;

    RootRef<ReplicatedInventory> root;
    NetObjectId id{};
    int32 value = 0;
};

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    return bytes;
}

// 새 송신 단계의 패킷을 모두 보내고 도착시킨다. 큰 레코드는 큰 것으로 밝혀지기만 한다.
void SendPackets(RpcEventBed& bed) noexcept {
    bed.Pass();
    TestPacket packet;
    do {
        bed.Write(packet, 0, FullPacket);
        if (packet.bytes != 0) {
            CHECK(bed.Read(packet) == ErrorCode::None);
            bed.Resolve(packet, true);
        }
    } while (packet.more);
}

void SendLarge(RpcEventBed& bed, NetMessageSender& sender) noexcept {
    bed.server.replication.SendLarge(bed.Connection(), sender, bed.server.context);
}

// 메시지 하나만 들어가는 자리에서 둘 다 끝없이 보내려 한다.
TEST(NetLargeTurn_CallsAndStateShareTheRoom) {
    ReplicationTypes types;
    for (const uint32 speakers : {1u, 3u}) {
        for (const uint32 heavies : {1u, 3u}) {
            for (const int32 callBytes : {1'500, 2'000}) {
                RpcEventBed bed(types);
                TestMessages messages(types.allocator);
                Budget narrow(messages, 256 * 1024);
                RpcEventBed::Object talks[3];
                for (uint32 at = 0; at < speakers; ++at) {
                    talks[at] = bed.Add();
                }

                Array<Heavy> states(types.allocator);
                for (uint32 at = 0; at < heavies; ++at) {
                    REQUIRE(states.TryEmplaceBack(bed));
                }

                // 만들기부터 크면 메시지로 간다. 그 크기를 잰다.
                SendPackets(bed);
                for (Heavy& state : states) {
                    state.Change(bed);
                }

                SendPackets(bed);
                SendLarge(bed, narrow);
                CHECK(messages.Count() == heavies);
                while (narrow.Deliver(bed)) {
                }

                narrow.capacity = narrow.largest + 200;
                REQUIRE(narrow.capacity < narrow.largest + static_cast<usize>(callBytes));
                const uint64 firstStates = bed.Sent(StatReplLargeRecords);
                uint32 called = 0;
                uint64 calls = 0;
                uint32 passes = 0;
                uint32 callsWait = 0;
                uint32 statesWait = 0;
                for (; passes < 60; ++passes) {
                    while (bed.Rpcs().PendingCalls(bed.Connection()) < 2 * speakers) {
                        bed.Server(talks[called++ % speakers])
                            .SendLoad(BytesOf(types.allocator, static_cast<usize>(callBytes)));
                        REQUIRE(bed.last.drop == NetRpcDrop::None);
                    }

                    for (Heavy& state : states) {
                        state.Change(bed);
                    }

                    SendPackets(bed);
                    const uint64 callsBefore = bed.Sent(StatRpcLarge);
                    const uint64 statesBefore = bed.Sent(StatReplLargeRecords);
                    SendLarge(bed, narrow);
                    callsWait = bed.Sent(StatRpcLarge) == callsBefore ? callsWait + 1 : 0;
                    statesWait =
                        bed.Sent(StatReplLargeRecords) == statesBefore ? statesWait + 1 : 0;
                    CHECK((callsWait < 4 && statesWait < 4));
                    CHECK(messages.Count() <= 1);
                    (void)narrow.Deliver(bed);
                }

                calls = bed.Sent(StatRpcLarge);
                const uint64 sentStates = bed.Sent(StatReplLargeRecords) - firstStates;
                CHECK((calls >= passes / 3 && sentStates >= passes / 3));

                // 멈추면 양쪽 모두 끝까지 간다.
                for (uint32 pass = 0; pass < 40; ++pass) {
                    SendPackets(bed);
                    SendLarge(bed, narrow);
                    (void)narrow.Deliver(bed);
                }

                CHECK((bed.Rpcs().PendingCalls(bed.Connection()) == 0 && messages.Count() == 0));
                Array<NetObjectId> ids(types.allocator);
                for (const Heavy& state : states) {
                    REQUIRE(ids.TryPushBack(state.id));
                }

                for (uint32 at = 0; at < speakers; ++at) {
                    REQUIRE(ids.TryPushBack(talks[at].id));
                }

                CHECK(HasConverged(bed.server, bed.Client(), bed.Connection(), ids.View()));
            }
        }
    }
}

// 레코드의 차례지만 자리가 아니라 제 앞의 메시지를 기다린다. 그동안 RPC는 남은 자리를 쓴다.
TEST(NetLargeTurn_CallsGoWhileStateWaitsForItsOwn) {
    constexpr uint32 Objects = 200;
    ReplicationTypes types;
    RpcEventBed bed(types);
    TestMessages messages(types.allocator);
    Budget wide(messages, 4 * NetMaxReliableMessageBytes);
    const auto first = bed.Add();
    const auto second = bed.Add();
    const auto third = bed.Add();
    Array<Heavy> states(types.allocator);
    for (uint32 at = 0; at < Objects; ++at) {
        REQUIRE(states.TryEmplaceBack(bed));
    }

    SendPackets(bed);
    for (Heavy& state : states) {
        state.Change(bed);
    }

    const auto call = [&](const RpcEventBed::Object& object) noexcept {
        bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
        CHECK(bed.last.drop == NetRpcDrop::None);
    };
    call(first);
    SendPackets(bed);
    SendLarge(bed, wide);
    const uint64 sentStates = bed.Sent(StatReplLargeRecords);
    CHECK((bed.Sent(StatRpcLarge) == 1 && sentStates > 10 && sentStates < Objects));

    call(second);
    SendPackets(bed);
    SendLarge(bed, wide);
    CHECK((bed.Sent(StatRpcLarge) == 2 && bed.Sent(StatReplLargeRecords) == sentStates));

    // 자리도 모자라면 레코드가 먼저다.
    call(third);
    SendPackets(bed);
    wide.capacity = wide.used + 1'600;
    REQUIRE(wide.largest > 1'600);
    SendLarge(bed, wide);
    CHECK((bed.Sent(StatRpcLarge) == 2 && bed.Sent(StatReplLargeRecords) == sentStates));
    // 앞의 RPC와 레코드 하나가 도착한다. 이제 레코드가 기다리는 것은 자리뿐이다.
    CHECK((wide.Deliver(bed) && wide.Deliver(bed)));
    REQUIRE((bed.HeardCount(first) == 1 && bed.HeardCount(second) == 0));

    wide.capacity = wide.used + wide.largest;
    SendLarge(bed, wide);
    CHECK((bed.Sent(StatRpcLarge) == 2 && bed.Sent(StatReplLargeRecords) == sentStates + 1));
    for (uint32 pass = 0; pass < 2 * Objects; ++pass) {
        (void)wide.Deliver(bed);
        SendPackets(bed);
        SendLarge(bed, wide);
    }

    CHECK((messages.Count() == 0 && bed.Sent(StatRpcLarge) == 3));
    CHECK(bed.Sent(StatReplLargeRecords) == Objects);
    CHECK((bed.HeardCount(first) == 1 && bed.HeardCount(second) == 1));
    CHECK((bed.HeardCount(third) == 1 && bed.server.replication.IsSettled(bed.Connection())));
}

// 레코드의 차례에 그 객체가 없어지거나 연결이 빠진다.
TEST(NetLargeTurn_EndsWithTheObjectAndTheConnection) {
    ReplicationTypes types;
    for (const bool leaves : {false, true}) {
        RpcEventBed bed(types);
        TestMessages messages(types.allocator);
        Budget narrow(messages, 256 * 1024);
        const auto object = bed.Add();
        Heavy state(bed);
        SendPackets(bed);
        state.Change(bed);
        bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
        bed.Server(object).SendLoad(BytesOf(types.allocator, 1'500));
        SendPackets(bed);
        narrow.capacity = 1'700;
        SendLarge(bed, narrow);
        CHECK((bed.Sent(StatRpcLarge) == 1 && bed.Sent(StatReplLargeRecords) == 0));
        CHECK(narrow.Deliver(bed));
        SendLarge(bed, narrow);
        CHECK(messages.Count() == 0); // 레코드가 더 큰 자리를 기다린다
        if (leaves) {
            bed.server.replication.RemoveConnection(bed.Connection());
            SendLarge(bed, narrow);
            CHECK(messages.Count() == 0);
            continue;
        }

        bed.server.replication.Unregister(state.id);
        SendPackets(bed);
        SendLarge(bed, narrow);
        CHECK((messages.Count() == 1 && narrow.Deliver(bed) && bed.HeardCount(object) == 2));
    }
}

} // namespace net_large_turn_tests_file
} // namespace rocks::net::test
