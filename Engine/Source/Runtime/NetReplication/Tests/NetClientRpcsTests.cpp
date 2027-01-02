#include "../Private/NetRpcWire.h"
#include "NetRpcTestSupport.h"
#include "NetStateNoteChecks.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>

// 클라이언트가 보내는 RPC의 흐름이다(Docs/Design/GameNetworking 8.14·8.16절).
namespace rocks::net::test {
namespace net_client_rpcs_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

template <usize Count>
bool HasLog(const RpcCommands& commands, const int32 (&expected)[Count]) noexcept {
    bool same = commands.log.Size() == Count;
    for (usize at = 0; same && at < Count; ++at) {
        same = commands.log[at] == expected[at];
    }

    return same;
}

// first부터 count개가 빠짐없이 순서대로 돌았는지다.
bool RanInOrder(const RpcCommands& commands, usize count, int32 first = 0) noexcept {
    bool same = commands.log.Size() == count;
    for (usize at = 0; same && at < count; ++at) {
        same = commands.log[at] == first + static_cast<int32>(at);
    }

    return same;
}

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    for (usize at = 0; at < count; ++at) {
        bytes[at] = static_cast<uint8>(at * 7);
    }

    return bytes;
}

TEST(NetClientRpcs_CallsRunOnTheServerInOrder) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    RpcCommands& theirs = bed.server.Get(object.root);
    for (int32 value = 0; value < 5; ++value) {
        mine.SendStep(value);
        CHECK(bed.last.drop == NetRpcDrop::None);
    }

    CHECK(bed.sender.PendingCalls() == 5);
    CHECK(bed.Carry() == 1);
    CHECK((theirs.log.IsEmpty() && bed.receiver.QueuedCount() == 5)); // 도는 것은 Run에서다
    CHECK((bed.sender.PendingCalls() == 0 && bed.sender.PendingBytes() == 0));
    bed.Run();
    CHECK((RanInOrder(theirs, 5) && mine.log.IsEmpty()));
    CHECK((bed.Sent(StatRpcConfirmed) == 5 && bed.Got(StatRpcExecuted) == 5));
    CHECK((bed.Sent(StatRpcResent) == 0 && bed.Got(StatRpcDuplicate) == 0));
    CHECK(bed.Carry() == 0);
}

// 못 부르는 까닭마다 다르게 답하고, 흐름에는 아무것도 남지 않는다.
TEST(NetClientRpcs_RefusedCallsSayWhy) {
    ReplicationTypes types;
    RpcBed bed(types, {.started = false});
    const auto object = bed.Add<RpcCommands>();
    const auto other = bed.Add<RpcCommands>({.owned = false});
    const auto model = bed.Add<RpcModel>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);

    // 시작 전에는 신뢰 RPC만 쥐고 있는다.
    mine.SendWave(1);
    CHECK(bed.last.drop == NetRpcDrop::NotStarted);
    mine.SendStep(2);
    CHECK((bed.last.drop == NetRpcDrop::None && bed.Carry() == 0));
    CHECK(bed.sender.PendingCalls() == 1);
    bed.Start();
    bed.Exchange();
    CHECK(HasLog(bed.server.Get(object.root), {2}));

    bed.On<RpcCommands>(other.id)->SendStep(1);
    CHECK(bed.last.drop == NetRpcDrop::NotOwner);
    // 클라이언트에만 있는 객체다.
    auto loose = bed.client.registry.NewObject<RpcCommands>(bed.client.host.access,
                                                            TypeIdOf<RpcCommands>(), {}, {});
    REQUIRE(loose);
    {
        auto borrow = bed.client.registry.Resolve<RpcCommands>(bed.client.host.access,
                                                               loose.Value().Handle());
        REQUIRE(borrow);
        borrow.Value().Get().Value()->SendStep(1);
    }

    CHECK(bed.last.drop == NetRpcDrop::NoObject);
    RpcModel& shown = *bed.On<RpcModel>(model.id);
    shown.SendShowText("a", shown.title);
    CHECK(bed.last.drop == NetRpcDrop::WrongSide);
    // 소유하지 않아서가 아니다. 소유해도 부를 수 없다.
    bed.Own(model.id, false);
    bed.Sync();
    shown.SendPlayHit(shown.hit, shown.stance, shown.marks, {});
    CHECK(bed.last.drop == NetRpcDrop::WrongSide);
    CHECK(bed.sender.PendingCalls() == 0);

    bed.sender.Close(NetRpcDrop::Disconnected, &bed.client.stats);
    mine.SendStep(3);
    CHECK((bed.last.drop == NetRpcDrop::Disconnected && bed.Carry() == 0));
}

// 보내지 못할 인자는 이름과 까닭을 대고, 빈도와 순번을 쓰지 않는다.
TEST(NetClientRpcs_BadArgumentsAreNamed) {
    ReplicationTypes types;
    // 한꺼번에 넷까지다.
    RpcBed bed(types, {.settings = {.maxPerSecond = 2.0, .maxLargeBytes = 0}});
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    for (uint32 turn = 0; turn < 20; ++turn) {
        mine.SendUpload(BytesOf(types.allocator, 2'001)); // NetMaxCount를 넘는다
        CHECK(bed.last.drop == NetRpcDrop::BadArgument);
        CHECK((bed.last.parameter == StringView("bytes") && bed.last.error != ErrorCode::None));
        mine.SendUpload(BytesOf(types.allocator, 1'200)); // 한 패킷에 들어가지 않는다
        CHECK(bed.last.drop == NetRpcDrop::TooLarge);
    }

    CHECK((bed.sender.PendingCalls() == 0 && bed.sender.PendingBytes() == 0));
    // 가지 못한 것은 빈도를 쓰지 않았다.
    for (int32 value = 0; value < 4; ++value) {
        mine.SendStep(value);
        CHECK(bed.last.drop == NetRpcDrop::None);
    }

    mine.SendStep(4);
    CHECK(bed.last.drop == NetRpcDrop::Rate);
    bed.Exchange();
    CHECK(RanInOrder(bed.server.Get(object.root), 4));
}

// 한 패킷의 끝까지 채우는 인자다.
TEST(NetClientRpcs_TheLargestArgumentsTravel) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = {.maxLargeBytes = 0}});
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    usize largest = 0;
    for (usize count = 1'060; count < 1'110; ++count) {
        mine.SendUpload(BytesOf(types.allocator, count));
        if (bed.last.drop == NetRpcDrop::TooLarge) {
            break;
        }

        CHECK(bed.last.drop == NetRpcDrop::None);
        largest = count;
        // 언제나 쓸 수 있는 자리만 준다.
        CHECK(bed.Carry(TestLeadingBytes + 3 + NetGuaranteedContentBytes) == 1);
        CHECK(bed.sender.PendingCalls() == 0);
        bed.Run();
        const RpcCommands& theirs = bed.server.Get(object.root);
        CHECK((!theirs.failed && theirs.blob.Size() == count &&
               theirs.blob[count - 1] == static_cast<uint8>((count - 1) * 7)));
        bed.now += 1'000 * RpcBed::MsNs;
    }

    CHECK((largest >= 1'080 && largest < 1'104));
}

TEST(NetClientRpcs_LossReorderAndDuplicatesKeepTheOrder) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    RpcCommands& theirs = bed.server.Get(object.root);
    RpcPacket packets[3];
    for (int32 value = 0; value < 3; ++value) {
        mine.SendStep(value);
        bed.sender.BeginPass(bed.now, &bed.client.stats);
        bed.Write(packets[value]);
        CHECK((packets[value].bytes != 0 && !packets[value].more));
    }

    // 앞의 것이 오지 않았으면 붙잡아 둔다.
    CHECK(bed.Read(packets[2]) == NetFrameOutcome::Accepted);
    CHECK(bed.Read(packets[1]) == NetFrameOutcome::Accepted);
    CHECK((bed.receiver.QueuedCount() == 0 && bed.receiver.HeldCount() == 2));
    bed.Run();
    CHECK(theirs.log.IsEmpty());
    // 붙잡은 것이 또 오면 버린다.
    CHECK(bed.Read(packets[2]) == NetFrameOutcome::Accepted);
    CHECK((bed.Got(StatRpcDuplicate) == 1 && bed.receiver.HeldCount() == 2));

    bed.Resolve(packets[2], true);
    bed.Resolve(packets[0], false);
    CHECK((bed.sender.PendingCalls() == 2 && bed.Carry() == 1)); // 0만 다시 간다
    CHECK((bed.Sent(StatRpcResent) == 1 && bed.receiver.HeldCount() == 0));
    bed.Run();
    CHECK(HasLog(theirs, {0, 1, 2}));

    // 늦은 것이 또 와도 한 번씩만 돈다. 결말도 뒤늦게 온다.
    for (RpcPacket& packet : packets) {
        CHECK(bed.Read(packet) == NetFrameOutcome::Accepted);
    }

    bed.Resolve(packets[1], true);
    bed.Run();
    CHECK((HasLog(theirs, {0, 1, 2}) && bed.Got(StatRpcDuplicate) == 4));
    CHECK((bed.sender.PendingCalls() == 0 && bed.Sent(StatRpcConfirmed) == 3));
}

// 순번의 폭(64)과 셈의 폭(65,536)을 모두 넘는다.
TEST(NetClientRpcs_SequencesWrapAround) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e9, .maxBytesPerSecond = 1.0e9}});
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    RpcCommands& theirs = bed.server.Get(object.root);
    int32 next = 0;
    bool ordered = true;
    for (uint32 turn = 0; turn < 2'100; ++turn) {
        for (uint32 call = 0; call < NetRpcWindow; ++call) {
            mine.SendStep(next + static_cast<int32>(call));
        }

        bed.Exchange(1'100);
        ordered = ordered && RanInOrder(theirs, NetRpcWindow, next);
        next += static_cast<int32>(NetRpcWindow);
        theirs.log.Clear();
        bed.now += 10 * RpcBed::MsNs;
    }

    CHECK((ordered && next > 65'536 && bed.sender.PendingCalls() == 0));
}

// 한 객체의 손실이 다른 객체를 막지 않는다.
TEST(NetClientRpcs_ObjectsDoNotBlockEachOther) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto first = bed.Add<RpcCommands>();
    const auto second = bed.Add<RpcCommands>();
    bed.On<RpcCommands>(first.id)->SendStep(1);
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    RpcPacket lost;
    bed.Write(lost);
    bed.On<RpcCommands>(first.id)->SendStep(2);
    bed.On<RpcCommands>(second.id)->SendStep(3);
    bed.Exchange();
    CHECK((bed.server.Get(first.root).log.IsEmpty() && bed.receiver.HeldCount() == 1));
    CHECK(HasLog(bed.server.Get(second.root), {3}));
    bed.Resolve(lost, false);
    bed.Exchange();
    CHECK(HasLog(bed.server.Get(first.root), {1, 2}));
}

TEST(NetClientRpcs_UnreliableCallsAreSentOnce) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    RpcCommands& theirs = bed.server.Get(object.root);
    mine.SendWave(1);
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    RpcPacket lost;
    bed.Write(lost);
    CHECK((lost.bytes != 0 && lost.itemCount == 0 && bed.sender.PendingCalls() == 0));
    bed.Resolve(lost, false);
    CHECK((bed.Carry() == 0 && bed.Sent(StatRpcUnreliableSent) == 1));

    // 부른 순서로 가지만, 앞의 신뢰 RPC를 기다리지 않는다.
    mine.SendStep(2);
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    bed.Write(lost);
    mine.SendWave(3);
    mine.SendWave(4);
    bed.Exchange();
    CHECK(HasLog(theirs, {3, 4}));
    bed.Resolve(lost, false);
    bed.Exchange();
    CHECK(HasLog(theirs, {3, 4, 2}));
}

TEST(NetClientRpcs_UnreliableCallsExpire) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    // 100 ms 동안 실리지 못했다. 자리가 없는 패킷이다. 송신 단계가 몇 번이었는지는 상관없다.
    mine.SendWave(1);
    RpcPacket packet;
    for (uint32 pass = 0; pass < 10; ++pass) {
        bed.sender.BeginPass(bed.now, &bed.client.stats);
        bed.Write(packet, TestLeadingBytes + 4);
        CHECK((packet.bytes == 0 && packet.more && bed.sender.PendingCalls() == 1));
        bed.now += (pass == 0 ? 90 : 1) * RpcBed::MsNs;
    }

    bed.now += RpcBed::MsNs;
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    CHECK((bed.sender.PendingCalls() == 0 && bed.SendDrops(NetRpcDrop::UnreliableExpired) == 1));

    // 자리가 모자라면 오래된 것부터 버린다.
    constexpr auto Room = static_cast<int32>(NetClientRpcs::MaxUnreliable);
    for (int32 value = 0; value < Room + 3; ++value) {
        mine.SendWave(value);
        CHECK(bed.last.drop == NetRpcDrop::None);
    }

    CHECK(bed.SendDrops(NetRpcDrop::UnreliableExpired) == 4);
    // 송신 단계 사이가 아주 길어도 한 번은 보낸다.
    bed.now += 5'000 * RpcBed::MsNs;
    bed.Exchange();
    CHECK(RanInOrder(bed.server.Get(object.root), NetClientRpcs::MaxUnreliable, 3));
}

// 상한을 넘으면 조용히 버리지 않고 연결을 닫게 한다.
TEST(NetClientRpcs_TooManyWaitingCallsOverflow) {
    ReplicationTypes types;
    for (const uint32 limit : {0U, 1U, 2U}) {
        String text(types.allocator);
        LogCounter logs(types.allocator, &text);
        NetRpcSettings settings{.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9};
        settings.maxPendingBytes = limit == 2 ? 3'000 : settings.maxPendingBytes;
        RpcBed bed(types, {.settings = settings});
        const auto object = bed.Add<RpcCommands>();
        const auto other = bed.Add<RpcCommands>();
        RpcCommands& mine = *bed.On<RpcCommands>(object.id);
        const auto blob = BytesOf(types.allocator, 1'000);
        // 객체 하나의 수, 객체 하나의 byte, 연결 전체의 byte다.
        const uint32 fits = limit == 0   ? static_cast<uint32>(NetClientRpcs::MaxStreamCalls)
                            : limit == 1 ? 65
                                         : 2;
        for (uint32 call = 0; call < fits; ++call) {
            if (limit == 0) {
                mine.SendStep(1);
            } else {
                (limit == 1 ? mine : *bed.On<RpcCommands>(call == 0 ? object.id : other.id))
                    .SendUpload(blob);
            }

            CHECK(bed.last.drop == NetRpcDrop::None);
        }

        CHECK((!bed.sender.HasOverflowed() && logs.errors == 0));
        if (limit == 0) {
            mine.SendStep(1);
        } else {
            mine.SendUpload(blob);
        }

        CHECK((bed.last.drop == NetRpcDrop::Disconnected && bed.sender.HasOverflowed()));
        CHECK(logs.errors == 1);
        CHECK(text.View().Contains(limit == 0 ? StringView("RpcCommands::Step x256")
                                              : StringView("RpcCommands::Upload x")));
        // 이제 아무것도 보내지 않는다. 순서에 구멍이 난 채 가면 안 된다.
        mine.SendStep(2);
        CHECK((bed.last.drop == NetRpcDrop::Disconnected && bed.Carry() == 0));
        CHECK((logs.errors == 1 && bed.sender.PendingCalls() == fits));
    }
}

TEST(NetClientRpcs_HalfOfTheLimitIsReportedOnce) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcBed bed(types, {.settings = {.maxPendingBytes = 4'000}});
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    const auto blob = BytesOf(types.allocator, 900);
    mine.SendUpload(blob);
    mine.SendUpload(blob);
    CHECK(logs.warnings == 0);
    mine.SendUpload(blob);
    mine.SendUpload(blob);
    CHECK((logs.warnings == 1 && bed.sender.PendingBytes() > 3'600));
    StringBuilder<> pending(types.allocator);
    CHECK(bed.sender.DescribePending(pending));
    CHECK(pending.View().EndsWith("Upload x4"));
}

// 한 객체에만 쌓여도 닫히기 전에 어느 RPC인지 안다. 객체마다 한 번이다.
TEST(NetClientRpcs_HalfFullObjectsAreReported) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    RpcBed bed(types,
               {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}, .started = false});
    const auto object = bed.Add<RpcCommands>();
    const auto other = bed.Add<RpcCommands>();
    constexpr auto Half = static_cast<int32>(NetClientRpcs::MaxStreamCalls / 2);
    uint32 expected = 0;
    for (const NetObjectId id : {object.id, other.id}) {
        RpcCommands& mine = *bed.On<RpcCommands>(id);
        for (int32 value = 0; value < Half; ++value) {
            mine.SendStep(value);
        }

        CHECK(logs.warnings == expected);
        for (int32 value = Half; value < 2 * Half; ++value) {
            mine.SendStep(value);
        }

        CHECK(logs.warnings == ++expected);
    }

    CHECK(text.View().Contains("RpcCommands::Step"));
    // 한꺼번에 가는 것은 32개씩이지만 순서대로 모두 닿는다.
    bed.Start();
    for (uint32 turn = 0; turn < 40 && bed.sender.PendingCalls() != 0; ++turn) {
        bed.Exchange();
    }

    CHECK(RanInOrder(bed.server.Get(object.root), 2 * Half));
    CHECK(RanInOrder(bed.server.Get(other.root), 2 * Half));
    CHECK((bed.sender.PendingBytes() == 0 && logs.errors == 0 && bed.violations == 0));
}

// 보낼 수 없게 된 것은 빈 순번이 되어 뒤의 것을 막지 않는다.
TEST(NetClientRpcs_LosingTheObjectLeavesEmptySequences) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    RpcCommands& theirs = bed.server.Get(object.root);
    // 0은 가다가 사라지고, 1은 아직 가지 않았다.
    mine.SendStep(0);
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    RpcPacket lost;
    bed.Write(lost);
    mine.SendStep(1);
    mine.SendWave(2);
    bed.Own(object.id, false);
    bed.Sync();
    CHECK(!bed.client.replication.IsOwned(object.id));
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    // 가는 중인 것은 결말을 기다린다.
    CHECK((bed.SendDrops(NetRpcDrop::NotOwner) == 2 && bed.sender.PendingCalls() == 1));
    bed.Resolve(lost, false);
    CHECK(bed.Carry() == 1);
    CHECK((bed.SendDrops(NetRpcDrop::NotOwner) == 3 && bed.sender.PendingCalls() == 0));
    CHECK((bed.Got(StatRpcEmpty) == 2 && bed.violations == 0));
    CHECK((bed.sender.PendingBytes() == 0 && bed.Carry() == 0));

    // 다시 소유하면 이어서 간다.
    bed.Own(object.id, true);
    bed.Sync();
    mine.SendStep(3);
    bed.Exchange();
    CHECK(HasLog(theirs, {3}));
}

TEST(NetClientRpcs_RemovedPartsLeaveEmptySequences) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    auto part = bed.server.Make<RpcCommands>();
    auto kept = bed.server.Make<RpcCommands>();
    for (const ObjectHandle added : {part.Handle(), kept.Handle()}) {
        CHECK(bed.server.replication.AddSubobject(object.id, added, bed.server.context));
    }

    bed.Sync();
    RpcCommands* mine = bed.On<RpcCommands>(object.id);
    bed.On<RpcCommands>(object.id, 1)->SendStep(1);
    bed.On<RpcCommands>(object.id, 2)->SendStep(2);
    mine->SendStep(3);
    bed.Exchange();
    CHECK((HasLog(bed.server.Get(part), {1}) && HasLog(bed.server.Get(kept), {2})));
    CHECK(HasLog(bed.server.Get(object.root), {3}));

    // 부분들은 한 흐름을 쓴다.
    bed.On<RpcCommands>(object.id, 1)->SendStep(4);
    bed.On<RpcCommands>(object.id, 1)->SendWave(5);
    bed.On<RpcCommands>(object.id, 2)->SendStep(6);
    CHECK(bed.server.replication.RemoveSubobject(part.Handle()));
    bed.Sync();
    bed.Exchange();
    CHECK((bed.SendDrops(NetRpcDrop::PartGone) == 2 && bed.Got(StatRpcEmpty) == 1));
    CHECK((HasLog(bed.server.Get(part), {1}) && HasLog(bed.server.Get(kept), {2, 6})));
}

// 실제 타입이 더한 RPC가 있으면 물려받은 타입으로 복제할 수 없다. 그 RPC가 조용히 사라진다.
TEST(NetClientRpcs_PartsAreNotReplicatedWithoutTheirRpcs) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    auto part = bed.server.Make<RpcModelChild>();
    CHECK(bed.server.replication
              .AddSubobject(object.id, part.Handle(), bed.server.context, TypeIdOf<RpcModel>())
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bed.server.replication.AddSubobject(object.id, part.Handle(), bed.server.context));
    bed.Sync();
    RpcModelChild& mine = *bed.On<RpcModelChild>(object.id, 1);
    mine.SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 5);
    mine.SendBoost();
    CHECK(bed.last.drop == NetRpcDrop::None);
    bed.Exchange();
    CHECK((bed.server.Get(part).calls == 2 && bed.server.Get(part).lastPower == 5));
}

TEST(NetClientRpcs_DestroyedObjectsDropTheirCalls) {
    ReplicationTypes types;
    RpcBed bed(types, {.server = {.maxObjects = 2}});
    auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    mine.SendStep(1);
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    RpcPacket late;
    bed.Write(late);
    mine.SendStep(2);
    mine.SendWave(3);
    bed.server.replication.Unregister(object.id);
    bed.Sync();
    CHECK(bed.client.Get<RpcCommands>(object.id) == nullptr);
    CHECK((bed.Carry() == 0 && bed.sender.PendingCalls() == 0));
    CHECK((bed.SendDrops(NetRpcDrop::ObjectGone) == 3 && bed.sender.PendingBytes() == 0));
    // 늦게 온 것은 없는 객체의 것이다. 위반이 아니다.
    CHECK(bed.Read(late) == NetFrameOutcome::Accepted);
    CHECK((bed.ReceiveDrops(NetRpcDrop::NoObject) == 1 && bed.violations == 0));

    // 같은 자리의 새 객체는 처음부터 센다. 앞 객체의 결말이 새 흐름을 건드리지 않는다.
    const auto next = bed.Add<RpcCommands>();
    REQUIRE(next.id.Index() == object.id.Index());
    bed.On<RpcCommands>(next.id)->SendStep(4);
    bed.Resolve(late, true);
    CHECK(bed.sender.PendingCalls() == 1);
    bed.Exchange();
    CHECK(HasLog(bed.server.Get(next.root), {4}));
    CHECK(bed.Read(late) == NetFrameOutcome::Accepted);
    CHECK(bed.ReceiveDrops(NetRpcDrop::NoObject) == 2);
}

// 범위를 나갔다 돌아온 객체는 새 회차다. 앞 회차의 것은 어느 쪽에서도 섞이지 않는다.
TEST(NetClientRpcs_ReenteringObjectsStartAgain) {
    ReplicationTypes types;
    for (const bool arrived : {false, true}) {
        RpcBed bed(types);
        const auto object = bed.Add<RpcCommands>({.filter = NetObjectFilter::OwnerOnly});
        RpcCommands* mine = bed.On<RpcCommands>(object.id);
        RpcCommands& theirs = bed.server.Get(object.root);
        mine->SendStep(1);
        bed.sender.BeginPass(bed.now, &bed.client.stats);
        RpcPacket late;
        bed.Write(late);
        mine->SendStep(2);

        bed.Own(object.id, false);
        TestPacket destroy;
        bed.server.Pass();
        WritePacket(bed.server, bed.connection, destroy);
        REQUIRE(destroy.bytes != 0);
        bed.Own(object.id, true);
        if (arrived) {
            CHECK(ReadPacket(bed.client, destroy.Body()) == ErrorCode::None);
        }

        bed.Sync();
        Resolve(bed.server, bed.connection, destroy, arrived);
        mine = bed.On<RpcCommands>(object.id);
        // 같은 순번이 두 회차에 있다.
        mine->SendStep(3);
        CHECK(bed.Read(late) == NetFrameOutcome::Accepted);
        CHECK((bed.ReceiveDrops(NetRpcDrop::StaleEpoch) == 1 && bed.violations == 0));
        bed.Resolve(late, true); // 앞 회차의 결말이다
        bed.Exchange();
        CHECK(HasLog(theirs, {3}));
        CHECK(bed.SendDrops(NetRpcDrop::StaleEpoch) == 2);
        mine->SendStep(4);
        bed.Exchange();
        CHECK(HasLog(theirs, {3, 4}));
    }
}

// 앞 World의 패킷의 결말은 이 World의 것이 아니다.
TEST(NetClientRpcs_IgnoresFatesFromTheWorldBefore) {
    ReplicationTypes types;
    RpcBed bed(types, {.server = {.worldEpoch = 21}});
    const auto object = bed.Add<RpcCommands>();
    bed.On<RpcCommands>(object.id)->SendStep(1);
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    RpcPacket packet;
    bed.Write(packet);
    RpcPacket old = packet;
    old.number = 99; // firstPacket보다 앞이다
    bed.Resolve(old, true);
    CHECK((bed.sender.PendingCalls() == 1 && bed.Sent(StatRpcConfirmed) == 0));
    CHECK(bed.Read(packet) == NetFrameOutcome::Accepted);
    bed.Resolve(packet, true);
    bed.Run();
    CHECK(HasLog(bed.server.Get(object.root), {1}));
}

// 자리나 장부가 모자라도 순서가 지켜지고 모두 간다.
TEST(NetClientRpcs_SmallPacketsCarryEverything) {
    ReplicationTypes types;
    RpcBed bed(types);
    RpcObject<RpcCommands> objects[3];
    for (RpcObject<RpcCommands>& object : objects) {
        object = bed.Add<RpcCommands>();
    }

    for (int32 value = 0; value < 12; ++value) {
        for (const RpcObject<RpcCommands>& object : objects) {
            bed.On<RpcCommands>(object.id)->SendStep(value);
        }
    }

    // 장부에 넷만 들어간다.
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    RpcPacket packet;
    bed.Write(packet, 1'100, 4);
    CHECK((packet.itemCount == 4 && !packet.more)); // 장부가 다 찼다
    CHECK(bed.Read(packet) == NetFrameOutcome::Accepted);
    bed.Resolve(packet, true);
    CHECK(bed.Carry(40) > 5);
    bed.Run();
    for (const RpcObject<RpcCommands>& object : objects) {
        CHECK(RanInOrder(bed.server.Get(object.root), 12));
    }
}

// 자리가 언제나 모자라도 한 객체만 가지 않는다.
TEST(NetClientRpcs_ObjectsTakeTurns) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
    RpcObject<RpcCommands> objects[4];
    for (RpcObject<RpcCommands>& object : objects) {
        object = bed.Add<RpcCommands>();
    }

    const auto blob = BytesOf(types.allocator, 200);
    for (uint32 pass = 0; pass < 40; ++pass) {
        for (const RpcObject<RpcCommands>& object : objects) {
            if (bed.server.Get(object.root).log.Size() + 4 > pass / 4) {
                bed.On<RpcCommands>(object.id)->SendUpload(blob);
            }
        }

        // 패스마다 하나만 들어간다.
        bed.sender.BeginPass(bed.now, &bed.client.stats);
        RpcPacket packet;
        bed.Write(packet, 260);
        CHECK(bed.Read(packet) == NetFrameOutcome::Accepted);
        bed.Resolve(packet, true);
        bed.Run();
        if (bed.sender.HasOverflowed()) {
            break;
        }
    }

    usize least = 1'000;
    usize most = 0;
    for (const RpcObject<RpcCommands>& object : objects) {
        const usize ran = bed.server.Get(object.root).log.Size();
        least = ran < least ? ran : least;
        most = ran > most ? ran : most;
    }

    CHECK((least != 0 && most - least <= 1));
}

// 비신뢰도 같다. 패킷을 채우는 객체가 있어도 뒤의 것이 낡아 버려지지 않는다.
TEST(NetClientRpcs_UnreliableCallsTakeTurns) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
    const auto busy = bed.Add<RpcCommands>();
    const auto quiet = bed.Add<RpcCommands>();
    const auto last = bed.Add<RpcCommands>();
    for (int32 pass = 0; pass < 30; ++pass) {
        for (int32 value = 0; value < 12; ++value) {
            bed.On<RpcCommands>(busy.id)->SendWave(value);
        }

        bed.On<RpcCommands>(quiet.id)->SendWave(pass);
        bed.On<RpcCommands>(last.id)->SendWave(pass);
        bed.sender.BeginPass(bed.now, &bed.client.stats);
        RpcPacket packet;
        bed.Write(packet, TestLeadingBytes + 80);
        CHECK((packet.more && bed.Read(packet) == NetFrameOutcome::Accepted));
        bed.Resolve(packet, true);
        bed.Run();
        bed.now += 30 * RpcBed::MsNs;
    }

    // 셋이 번갈아 가므로 적어도 열 번은 맨 앞이다.
    CHECK(bed.server.Get(quiet.root).log.Size() >= 10);
    CHECK(bed.server.Get(last.root).log.Size() >= 10);
    CHECK(bed.server.Get(busy.root).log.Size() >= 10);
}

// 할당이 어디에서 실패해도 반쯤 넣은 것이 남지 않는다.
TEST(NetClientRpcs_SubmitFailsWhole) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 60; ++attempt) {
        RpcBed bed(types);
        const auto object = bed.Add<RpcCommands>();
        RpcCommands& mine = *bed.On<RpcCommands>(object.id);
        const auto blob = BytesOf(types.allocator, 50);
        ScopedNetAllocatorOverride scope(failing);
        failing.FailOnAttempt(attempt);
        mine.SendUpload(blob);
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (failed) {
            ++failures;
            CHECK(bed.last.drop == NetRpcDrop::NoMemory);
            CHECK((bed.sender.PendingCalls() == 0 && bed.sender.PendingBytes() == 0));
            mine.SendUpload(blob);
        }

        CHECK(bed.last.drop == NetRpcDrop::None);
        bed.Exchange();
        CHECK(HasLog(bed.server.Get(object.root), {50}));
        // 이 범위의 할당기로 만든 것은 bed와 함께 없어진다. failing이 더 오래 산다.
        if (!failed) {
            break;
        }
    }

    CHECK(failures >= 5);
}

// 쪽지를 만들 메모리가 없으면 잘렸다고 적는다. 앞의 것만 적으면 나머지가 설명 없는 것이 된다.
TEST(NetClientRpcs_WithoutMemoryTheNotesAreCut) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    uint32 cuts = 0;
    bool isFinished = false;
    for (uint64 attempt = 1; !isFinished; ++attempt) {
        REQUIRE(attempt < 60);
        RpcBed bed(types);
        const auto object = bed.Add<RpcCommands>();
        for (int32 step = 0; step < 12; ++step) {
            bed.On<RpcCommands>(object.id)->SendStep(step);
        }

        bed.sender.BeginPass(bed.now, &bed.client.stats);
        RpcPacket packet;
        NetPacketWriter writer(Span<uint8>(packet.body), TestLedgerItems);
        {
            ScopedNetAllocatorOverride scope(failing);
            NetPacketNotes notes;
            writer.SetNotes(&notes);
            failing.FailOnAttempt(attempt);
            (void)bed.sender.WriteFrames(writer, &bed.client.stats);
            isFinished = failing.Attempts() < attempt;
            failing.DisableFailure();
            writer.SetNotes(nullptr);
            packet.bytes = writer.FrameCount() == 0 ? 0 : writer.Body().Size();
            if (notes.IsCut()) {
                CHECK((packet.bytes != 0 && !isFinished));
                ++cuts;
            } else {
                CheckPacketNotes(bed.client.replication.Table(), bed.server.schemaNames,
                                 writer.Body(), notes);
            }
        }

        for (const NetPacketItem& item : writer.Items()) {
            packet.items[packet.itemCount++] = item;
        }

        // 실패한 것이 쪽지면 RPC는 이미 갔고, 아니면 다음에 간다.
        if (packet.bytes != 0) {
            CHECK(bed.Read(packet) == NetFrameOutcome::Accepted);
            bed.Resolve(packet, true);
        }

        bed.Exchange();
        CHECK(RanInOrder(bed.server.Get(object.root), 12));
    }

    CHECK(cuts >= 2); // 쪽지와 패킷의 주석이 저마다 메모리를 쓴다
}

} // namespace net_client_rpcs_tests_file
} // namespace rocks::net::test
