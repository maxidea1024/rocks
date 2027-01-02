#include "../Private/NetRpcWire.h"
#include "NetRpcTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/NFailAllocator.h>

// 서버가 받은 RPC를 가리고 돌리는 시험이다(Docs/Design/GameNetworking 8.16절).
namespace rocks::net::test {
namespace net_server_rpcs_tests_file {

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

// 클라이언트가 만든 항목 하나를 풀어 둔 것이다. 시험이 고쳐서 다시 보낸다.
struct Forged {
    NetRpcItem item{};
    uint8 bits[1'104]{};
};

class Forger {
public:
    explicit Forger(RpcBed& bed) noexcept : bed_(&bed) {
    }

    // 클라이언트가 지금 보낼 것의 첫 항목이다. 클라이언트에는 도착한 것으로 해 둔다.
    Forged Take() noexcept {
        bed_->sender.BeginPass(bed_->now, &bed_->client.stats);
        RpcPacket packet;
        bed_->Write(packet, 1'150);
        bed_->Resolve(packet, true);
        Forged taken;
        NetFrameReader frames(packet.Body());
        NetFrameView frame;
        while (frames.Next(frame)) {
            if (frame.kind != NetFrameKind::Rpc) {
                continue;
            }

            NetBitReader reader(frame.content);
            const NetRpcHeader header = ReadRpcHeader(reader);
            CHECK(reader.ReadBool());
            taken.item =
                ReadRpcItem(reader, header.indexBits, bed_->server.replication.MaxObjects());
            NetBitWriter writer{Span<uint8>(taken.bits)};
            for (uint32 bit = 0; bit < taken.item.length; ++bit) {
                writer.WriteBool(reader.ReadBool());
            }

            CHECK(!reader.HasFailed());
            return taken;
        }

        CHECK(false);
        return taken;
    }

    void Begin(int32 worldEpoch = -1, int32 indexBits = -1) noexcept {
        const NetServerReplication& replication = bed_->server.replication;
        writer_.RollBack(NetBitWriter(Span<uint8>(empty_)).Mark());
        WriteRpcHeader(writer_,
                       worldEpoch >= 0 ? static_cast<uint8>(worldEpoch) : replication.WorldEpoch(),
                       indexBits >= 0 ? static_cast<uint32>(indexBits) : replication.IndexBits());
    }

    void Add(const Forged& forged) noexcept {
        WriteRpcItem(writer_, forged.item, bed_->server.replication.IndexBits());
        NetBitReader reader{Span<const uint8>(forged.bits)};
        for (uint32 bit = 0; bit < forged.item.length; ++bit) {
            writer_.WriteBool(reader.ReadBool());
        }
    }

    NetFrameOutcome End() noexcept {
        writer_.WriteBool(false);
        CHECK(!writer_.HasOverflowed());
        return bed_->ReadBytes(writer_.View());
    }

    NetFrameOutcome Send(const Forged& forged) noexcept {
        Begin();
        Add(forged);
        return End();
    }

    NetBitWriter& Bits() noexcept {
        return writer_;
    }

private:
    RpcBed* bed_;
    uint8 body_[16'384]{};
    uint8 empty_[1]{};
    NetBitWriter writer_{Span<uint8>(body_)};
};

Array<uint8> BytesOf(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    return bytes;
}

TEST(NetServerRpcs_RunInTheOrderTheyCame) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto first = bed.Add<RpcCommands>();
    const auto second = bed.Add<RpcCommands>();
    static Array<int32>* order = nullptr;
    Array<int32> seen(types.allocator);
    order = &seen;
    for (const RpcObject<RpcCommands>* object : {&first, &second}) {
        bed.server.Get(object->root).hook = [](RpcCommands&, int32 value, void*) noexcept {
            CHECK(order->TryPushBack(value));
        };
    }

    // 부른 순서가 아니라 온 순서다.
    bed.On<RpcCommands>(second.id)->SendStep(1);
    CHECK(bed.Carry() == 1);
    bed.On<RpcCommands>(first.id)->SendStep(2);
    CHECK(bed.Carry() == 1);
    bed.On<RpcCommands>(second.id)->SendWave(3);
    CHECK(bed.Carry() == 1);
    CHECK((seen.IsEmpty() && bed.receiver.QueuedCount() == 3));
    CHECK(bed.server.stats.Value(StatRpcQueueDepth) == 3.0);
    bed.Run();
    CHECK((seen.Size() == 3 && seen[0] == 1 && seen[1] == 2 && seen[2] == 3));
    CHECK(bed.server.stats.Value(StatRpcQueueDepth) == 0.0);
}

// 본문은 누가 언제 보냈는지 안다. 받은 때의 tick이고 도는 때의 것이 아니다.
TEST(NetServerRpcs_BodiesKnowTheirSender) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& theirs = bed.server.Get(object.root);
    theirs.hookUser = &bed;
    theirs.hook = [](RpcCommands&, int32, void* user) noexcept {
        RpcBed& mine = *static_cast<RpcBed*>(user);
        const rocks::detail::RpcCall* call = rocks::detail::RpcScope::Current();
        REQUIRE(call != nullptr);
        CHECK((call->fromNetwork && call->connection == RpcBed::PublicConnection));
        CHECK((call->caller == mine.player.Handle() && call->serverTick == 100));
        CHECK((call->registry == &mine.server.registry && call->target == RpcTarget::Server));
        CHECK(mine.server.registry.Resolve<RpcCommands>(mine.server.access, call->object));
    };
    bed.On<RpcCommands>(object.id)->SendStep(1);
    CHECK(bed.Carry() == 1);
    bed.tick = 200;
    bed.Run();
    CHECK((HasLog(theirs, {1}) && rocks::detail::RpcScope::Current() == nullptr));
}

struct HeardTimes {
    Array<RpcTime> times;

    template <class T>
    void Listen(T& object) noexcept {
        object.hookUser = this;
        object.hook = [](T&, int32, void* user) noexcept {
            const rocks::detail::RpcCall* call = rocks::detail::RpcScope::Current();
            REQUIRE(call != nullptr);
            CHECK(static_cast<HeardTimes*>(user)->times.TryPushBack(call->time));
        };
    }
};

// 부른 때는 RPC마다의 것이다. 다시 보낸 것도 처음의 것을 갖는다.
TEST(NetServerRpcs_ResentCallsKeepTheirTime) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    HeardTimes heard{.times = Array<RpcTime>(types.allocator)};
    heard.Listen(bed.server.Get(object.root));
    const RpcTime first{.tick = 98, .fraction = 0.5F, .viewTick = 90, .viewFraction = 0.25F};
    const RpcTime second{.tick = 99, .viewTick = 91};
    bed.sender.SetTime(first);
    bed.On<RpcCommands>(object.id)->SendStep(1);
    RpcPacket lost;
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    bed.Write(lost);
    bed.Resolve(lost, false);
    bed.sender.SetTime(second);
    bed.On<RpcCommands>(object.id)->SendStep(2);
    bed.On<RpcCommands>(object.id)->SendStep(3);
    bed.Exchange();
    REQUIRE(heard.times.Size() == 3);
    CHECK((heard.times[0] == first && heard.times[1] == second && heard.times[2] == second));
}

// 있을 수 없는 앞쪽만 자른다. 지난 쪽은 쓰는 코드가 정한다.
TEST(NetServerRpcs_TimesAreTrimmed) {
    struct Case {
        RpcTime said;
        RpcTime heard;
    };
    const Case cases[] = {
        {{}, {}},
        {{.tick = 3, .viewTick = 2}, {.tick = 3, .viewTick = 2}},
        {{.tick = 116, .fraction = 0.5F, .viewTick = 99, .viewFraction = 0.5F},
         {.tick = 116, .fraction = 0.5F, .viewTick = 99, .viewFraction = 0.5F}},
        {{.tick = 117, .fraction = 0.5F}, {.tick = 116}},
        {{.tick = 0xFFFF'FFFF, .viewTick = 0xFFFF'FFFF, .viewFraction = 0.5F},
         {.tick = 116, .viewTick = 100}},
        {{.tick = 110, .viewTick = 100, .viewFraction = 0.5F}, {.tick = 110, .viewTick = 100}},
        {{.tick = 110, .viewTick = 105, .viewFraction = 0.5F}, {.tick = 110, .viewTick = 100}},
        {{.tick = 90, .fraction = 0.25F, .viewTick = 90, .viewFraction = 0.5F},
         {.tick = 90, .fraction = 0.25F, .viewTick = 90, .viewFraction = 0.25F}},
    };
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    HeardTimes heard{.times = Array<RpcTime>(types.allocator)};
    heard.Listen(bed.server.Get(object.root));
    for (const Case& each : cases) {
        bed.sender.SetTime(each.said);
        bed.On<RpcCommands>(object.id)->SendStep(1);
        bed.Exchange();
        REQUIRE(!heard.times.IsEmpty());
        CHECK(heard.times[heard.times.Size() - 1] == each.heard);
    }

    bed.tick = 0; // 아직 한 번도 돌지 않았다
    bed.sender.SetTime({.tick = 10, .viewTick = 9});
    bed.On<RpcCommands>(object.id)->SendStep(1);
    bed.Exchange();
    CHECK(heard.times[heard.times.Size() - 1] == RpcTime{.tick = 10});
}

// 객체, 이름, 클래스, 에셋이 서버의 것으로 풀린다.
TEST(NetServerRpcs_ArgumentsResolveHere) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    const auto other = bed.Add<ReplicatedWriter>({.owned = false});
    const auto away = bed.Add<ReplicatedWriter>({.filter = NetObjectFilter::OwnerOnly});
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    RpcCommands& theirs = bed.server.Get(object.root);
    const auto handleOf = [&](NetObjectId id) noexcept {
        return bed.client.replication.Store().Object(bed.client.replication.StateOf(id, 0));
    };
    const auto name = types.names.TryIntern("Sword");
    REQUIRE(name);
    SoftObjectRef<> icon(types.allocator);
    REQUIRE(icon.TryAssign(AssetId{{5, 6}}, ""));
    mine.SendPoint(WeakObjectRef<Object>(handleOf(other.id)), name.Value(),
                   ClassRef<ReplicatedModel>::Of<ReplicatedModelChild>(), icon);
    CHECK(bed.last.drop == NetRpcDrop::None);
    bed.Exchange();
    CHECK((theirs.log.Size() == 1 && !theirs.failed && theirs.target == other.root.Handle()));
    CHECK((theirs.label == name.Value() && theirs.asset.asset == icon.asset));
    CHECK(theirs.kind == ClassRef<ReplicatedModel>::Of<ReplicatedModelChild>());

    // 비어 있는 것은 비어 있는 채로 온다.
    const SoftObjectRef<> none(types.allocator);
    mine.SendPoint({}, {}, {}, none);
    bed.Exchange();
    CHECK((theirs.log.Size() == 2 && theirs.target.IsNull() && theirs.label == Name{}));
    CHECK((theirs.kind.IsNull() && theirs.asset.asset == AssetId{}));

    // 서버에 없는 이쪽 객체는 null로 가고 센다.
    auto loose = bed.client.registry.NewObject<ReplicatedModel>(
        bed.client.host.access, TypeIdOf<ReplicatedModel>(), {}, {});
    REQUIRE(loose);
    mine.SendPoint(WeakObjectRef<Object>(loose.Value().Handle()), {}, {}, none);
    bed.Exchange();
    CHECK((theirs.log.Size() == 3 && theirs.target.IsNull()));
    CHECK(bed.Sent(StatRpcUnresolvedArg) == 1);

    // 가는 사이 이 연결의 범위에서 나갔다. 부르지 않는다. 뒤의 것은 그대로 돈다.
    mine.SendPoint(WeakObjectRef<Object>(handleOf(away.id)), {}, {}, none);
    bed.Own(away.id, false);
    bed.server.Pass();
    mine.SendStep(9);
    bed.Exchange();
    CHECK((theirs.log.Size() == 4 && theirs.log[3] == 9));
    CHECK((bed.ReceiveDrops(NetRpcDrop::ArgUnresolved) == 1 && bed.violations == 0));
}

// 서버의 이름표에 없는 이름은 만들지 않는다. 상대가 표를 키우지 못한다.
TEST(NetServerRpcs_UnknownNamesAreNotAdded) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    Forger forger(bed);
    const auto known = types.names.TryIntern("KnownWord");
    REQUIRE(known);
    const SoftObjectRef<> none(types.allocator);
    bed.On<RpcCommands>(object.id)->SendPoint({}, known.Value(), {}, none);
    Forged forged = forger.Take();
    // 글자 하나를 바꾸면 모르는 이름이다. 어느 bit인지는 몰라도 되게 하나씩 뒤집어 본다.
    const uint64 before = types.names.Stats().entryCount;
    uint32 unresolved = 0;
    for (uint32 bit = 0; bit < forged.item.length; ++bit) {
        Forged wrong = forged;
        wrong.bits[bit / 8] = static_cast<uint8>(wrong.bits[bit / 8] ^ (1U << (bit % 8)));
        wrong.item.sequence = static_cast<uint16>(forged.item.sequence + bit);
        const uint64 drops = bed.ReceiveDrops(NetRpcDrop::ArgUnresolved);
        CHECK(forger.Send(wrong) == NetFrameOutcome::Accepted);
        unresolved += bed.ReceiveDrops(NetRpcDrop::ArgUnresolved) != drops ? 1 : 0;
    }

    CHECK((unresolved > 20 && types.names.Stats().entryCount == before));
}

// 소유하지 않은 객체를 부른 것이 엇갈린 것인지 거짓인지 가린다.
TEST(NetServerRpcs_OnlyOwnersMayCall) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& theirs = bed.server.Get(object.root);
    Forger forger(bed);
    bed.On<RpcCommands>(object.id)->SendStep(1);
    Forged forged = forger.Take();
    bed.Own(object.id, false);
    bed.server.Pass();
    // 상대는 아직 소유를 잃은 것을 모른다.
    CHECK(forger.Send(forged) == NetFrameOutcome::Accepted);
    CHECK((bed.violations == 0 && bed.ReceiveDrops(NetRpcDrop::NotOwner) == 1));
    // 안 뒤에 보낸 것이다.
    bed.Sync();
    ++forged.item.sequence;
    CHECK(forger.Send(forged) == NetFrameOutcome::Accepted);
    CHECK((bed.violations == 1 && bed.ReceiveDrops(NetRpcDrop::Violation) == 1));
    // 빈 순번은 아무것도 부르지 않으므로 언제 와도 된다.
    ++forged.item.sequence;
    forged.item.live = false;
    forged.item.length = 0;
    CHECK(forger.Send(forged) == NetFrameOutcome::Accepted);
    CHECK((bed.violations == 1 && bed.Got(StatRpcEmpty) == 1));

    // 순번은 모두 받은 것이다. 다시 소유하면 이어진다.
    bed.Own(object.id, true);
    bed.Sync();
    forged = {};
    bed.On<RpcCommands>(object.id)->SendStep(4);
    forged = forger.Take();
    forged.item.sequence = 3;
    CHECK(forger.Send(forged) == NetFrameOutcome::Accepted);
    bed.Run();
    CHECK(HasLog(theirs, {4}));
}

// 받은 뒤 돌기 전에 바뀐 것은 도는 때의 것을 따른다.
TEST(NetServerRpcs_ChangesBeforeTheRunCount) {
    ReplicationTypes types;
    for (const uint32 change : {0U, 1U, 2U, 3U, 4U}) {
        RpcBed bed(types);
        auto object = bed.Add<RpcCommands>();
        RpcCommands& mine = *bed.On<RpcCommands>(object.id);
        mine.SendStep(1);
        mine.SendWave(2);
        CHECK(bed.Carry() == 1);
        NetRpcDrop why = NetRpcDrop::NoObject;
        switch (change) {
        case 0: // 소유가 바뀌었다
            bed.Own(object.id, false);
            bed.server.Pass();
            why = NetRpcDrop::NotOwner;
            break;
        case 1: // 파괴를 요청했다
            bed.dying = object.root.Handle();
            break;
        case 2: // 복제를 끝냈다
            bed.server.replication.Unregister(object.id);
            break;
        case 3: // 접속자가 떠났다
            bed.gone = true;
            why = NetRpcDrop::CallerGone;
            break;
        default: // 연결을 없앴다
            bed.receiver.RemoveConnection(bed.connection);
            why = NetRpcDrop::Disconnected;
            break;
        }

        bed.Run();
        CHECK((bed.server.Get(object.root).log.IsEmpty() && bed.ReceiveDrops(why) == 2));
        CHECK((bed.receiver.QueuedCount() == 0 && bed.violations == 0));
    }
}

// 틀린 항목 하나가 뒤의 항목도, 순서도 막지 않는다. 패킷은 받은 것이다.
TEST(NetServerRpcs_BrokenCallsDoNotBlockOthers) {
    ReplicationTypes types;
    for (const uint32 fault : {0U, 1U, 2U, 3U, 4U, 5U, 6U}) {
        RpcBed bed(types);
        const auto object = bed.Add<RpcCommands>();
        const auto model = bed.Add<RpcModel>();
        Forger forger(bed);
        RpcModel& shown = *bed.On<RpcModel>(model.id);
        shown.SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 5);
        Forged aim = forger.Take();
        const NetTypeSchema& type = *types.table.At(types.table.Find(TypeIdOf<RpcModel>()));
        bed.On<RpcCommands>(object.id)->SendStep(7);
        const Forged step = forger.Take();
        bool violates = true;
        switch (fault) {
        case 0: // 없는 RPC
            aim.item.number = 200;
            break;
        case 1: // 클라이언트로 가는 RPC
            for (uint8 number = 0; number < type.Rpcs().Size(); ++number) {
                aim.item.number = type.Rpcs()[number].Net().target == RpcTarget::OwnerClient
                                      ? number
                                      : aim.item.number;
            }

            break;
        case 2: // 인자가 짧다
            aim.item.length -= 1;
            break;
        case 3: // 인자가 길다
            aim.item.length += 9;
            break;
        case 4: // 신뢰성이 다르다
            aim.item.reliable = false;
            break;
        case 5: // 없는 부분은 방금 없앤 것일 수 있다
            aim.item.part = 9;
            violates = false;
            break;
        default: // 범위 밖의 값(0..100)
            for (uint32 bit = 0; bit < aim.item.length; ++bit) {
                aim.bits[bit / 8] = 0xFF;
            }

            break;
        }

        forger.Begin();
        forger.Add(aim);
        forger.Add(step);
        CHECK(forger.End() == NetFrameOutcome::Accepted);
        CHECK((bed.violations == (violates ? 1 : 0) && bed.receiver.QueuedCount() == 1));
        CHECK(bed.ReceiveDrops(violates ? NetRpcDrop::Violation : NetRpcDrop::NoObject) == 1);
        CHECK((fault == 0 || !violates || !bed.lastRpc.IsEmpty()));
        // 그 객체의 다음 것도 이어진다.
        bed.now += 1'000 * RpcBed::MsNs;
        shown.SendRequestAim(Vec3(2.0F, 0.0F, 0.0F), 6);
        Forged next = forger.Take();
        next.item.sequence = fault == 4 ? 0 : 1;
        CHECK(forger.Send(next) == NetFrameOutcome::Accepted);
        bed.Run();
        CHECK(HasLog(bed.server.Get(object.root), {7}));
        CHECK((bed.server.Get(model.root).calls == 1 && bed.server.Get(model.root).lastPower == 6));
    }
}

// 읽을 수 없는 frame은 통째로 틀린 것이고, 앞에서 읽은 것은 남는다.
TEST(NetServerRpcs_BrokenFramesAreRejected) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    Forger forger(bed);
    bed.On<RpcCommands>(object.id)->SendStep(7);
    const Forged step = forger.Take();
    CHECK(bed.ReadBytes({}) == NetFrameOutcome::Rejected);

    forger.Begin(-1, static_cast<int32>(bed.server.replication.IndexBits()) + 1);
    CHECK(forger.End() == NetFrameOutcome::Rejected);

    Forged wrong = step;
    wrong.item.object = NetObjectId(0, 1);
    CHECK(forger.Send(wrong) == NetFrameOutcome::Rejected);

    // 끝난 뒤에 무언가 더 있다.
    forger.Begin();
    forger.Bits().WriteBits(0, 24);
    CHECK(forger.End() == NetFrameOutcome::Rejected);

    // 끝이 없다.
    forger.Begin();
    forger.Add(step);
    forger.Bits().WriteBool(true);
    CHECK(forger.End() == NetFrameOutcome::Rejected);
    CHECK((bed.receiver.QueuedCount() == 1 && bed.violations == 0)); // 연결이 센다
    CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    CHECK(bed.Got(StatRpcDuplicate) == 1);
    bed.Run();
    CHECK(HasLog(bed.server.Get(object.root), {7}));
}

TEST(NetServerRpcs_FramesOfOthersAreSkipped) {
    ReplicationTypes types;
    RpcBed bed(types, {.server = {.worldEpoch = 5}});
    const auto object = bed.Add<RpcCommands>();
    Forger forger(bed);
    bed.On<RpcCommands>(object.id)->SendStep(7);
    const Forged step = forger.Take();
    // 앞 World의 것은 뒤가 무엇이든 보지 않는다.
    forger.Begin(4, static_cast<int32>(bed.server.replication.IndexBits()) + 1);
    forger.Bits().WriteBits(0x1FF, 9);
    CHECK(forger.End() == NetFrameOutcome::Accepted);
    CHECK((bed.Got(StatRpcEpochSkipped) == 1 && bed.Got(StatRpcReceived) == 0));

    // 모르는 연결의 것이다.
    forger.Begin();
    forger.Add(step);
    forger.Bits().WriteBool(false);
    NetBitReader reader(forger.Bits().View());
    CHECK(bed.receiver.ReadFrame(bed.connection + 1, reader, bed.now, bed.tick) ==
          NetFrameOutcome::Accepted);
    NetBitReader none(forger.Bits().View());
    CHECK(bed.receiver.ReadFrame(0, none, bed.now, bed.tick) == NetFrameOutcome::Accepted);
    CHECK((bed.receiver.QueuedCount() == 0 && bed.Got(StatRpcReceived) == 0));
    CHECK(bed.receiver.AddConnection(0, bed.now).Error() == ErrorCode::InvalidArgument);
    CHECK(bed.receiver.AddConnection(bed.connection, bed.now).Error() ==
          ErrorCode::InvalidArgument);
    bed.receiver.RemoveConnection(77);
}

// 회차가 다른 것은 순번을 적지 않는다.
TEST(NetServerRpcs_OtherStreamsLeaveTheSequence) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    Forger forger(bed);
    bed.On<RpcCommands>(object.id)->SendStep(1);
    const Forged step = forger.Take();
    Forged wrong = step;
    ++wrong.item.stream;
    CHECK(forger.Send(wrong) == NetFrameOutcome::Accepted);
    CHECK(bed.ReceiveDrops(NetRpcDrop::StaleEpoch) == 1);
    wrong = step;
    wrong.item.object =
        NetObjectId(object.id.Index(), static_cast<uint8>(object.id.Generation() + 1));
    CHECK(forger.Send(wrong) == NetFrameOutcome::Accepted);
    wrong.item.object = NetObjectId(object.id.Index() + 50, 0);
    CHECK(forger.Send(wrong) == NetFrameOutcome::Accepted);
    CHECK((bed.ReceiveDrops(NetRpcDrop::NoObject) == 2 && bed.violations == 0));
    CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    bed.Run();
    CHECK(HasLog(bed.server.Get(object.root), {1}));
}

TEST(NetServerRpcs_CallsBeforeTheStartAreViolations) {
    ReplicationTypes types;
    RpcBed bed(types, {.started = false});
    const auto object = bed.Add<RpcCommands>();
    bed.sender.SetStarted();
    Forger forger(bed);
    bed.On<RpcCommands>(object.id)->SendStep(1);
    const Forged step = forger.Take();
    CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    CHECK((bed.violations == 1 && bed.ReceiveDrops(NetRpcDrop::NotStarted) == 1));
    CHECK(bed.lastRpc.IsEmpty());
    bed.receiver.SetStarted(bed.connection);
    CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    bed.Run();
    CHECK((HasLog(bed.server.Get(object.root), {1}) && bed.violations == 1));
}

// 생성의 확인이 늦은 객체도 부를 수 있다. 맞는 회차를 아는 것이 받았다는 증거다.
TEST(NetServerRpcs_ObjectsMayBeCalledBeforeTheirCreationIsConfirmed) {
    ReplicationTypes types;
    RpcBed bed(types);
    auto root = bed.server.Make<RpcCommands>();
    const NetObjectId id = bed.Register(root.Handle(), {});
    bed.server.Pass();
    TestPacket create;
    WritePacket(bed.server, bed.connection, create);
    CHECK(ReadPacket(bed.client, create.Body()) == ErrorCode::None);
    CHECK(bed.server.replication.RecordState(bed.connection, id) == NetRecordState::Creating);
    bed.On<RpcCommands>(id)->SendStep(3);
    bed.Exchange();
    CHECK((HasLog(bed.server.Get(root), {3}) && bed.violations == 0));
    Resolve(bed.server, bed.connection, create, true);
}

// 신뢰 RPC는 빈도를 넘어도 잃지 않고 기다린다. 다른 객체는 기다리지 않는다.
TEST(NetServerRpcs_ReliableCallsWaitForTheirRate) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    const auto other = bed.Add<RpcCommands>();
    RpcCommands& theirs = bed.server.Get(object.root);
    Forger forger(bed);
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    mine.SendSlow(0);
    Forged slow = forger.Take();
    mine.SendStep(100);
    Forged step = forger.Take();
    // 한꺼번에 2번, 초당 2번인 것이 다섯이다. 회선이 멈췄다 풀렸다.
    forger.Begin();
    for (uint16 sequence = 0; sequence < 5; ++sequence) {
        slow.item.sequence = sequence;
        forger.Add(slow);
    }

    step.item.sequence = 5;
    forger.Add(step);
    CHECK(forger.End() == NetFrameOutcome::Accepted);
    bed.On<RpcCommands>(other.id)->SendStep(1);
    CHECK(bed.Carry() == 1);
    bed.Run();
    CHECK((theirs.log.Size() == 2 && HasLog(bed.server.Get(other.root), {1})));
    CHECK((bed.receiver.QueuedCount() == 4 && bed.Got(StatRpcDeferredRate) == 1));
    bed.Run(); // 시간이 흐르지 않았다. 같은 것을 두 번 세지 않는다
    CHECK((theirs.log.Size() == 2 && bed.Got(StatRpcDeferredRate) == 1));
    for (uint32 turn = 0; turn < 3; ++turn) {
        bed.now += 501 * RpcBed::MsNs;
        bed.Run();
        CHECK(theirs.log.Size() == (turn < 2 ? 3 + turn : 6));
    }

    CHECK(HasLog(theirs, {0, 0, 0, 0, 0, 100}));
    CHECK((bed.receiver.QueuedCount() == 0 && bed.floods == 0));
}

TEST(NetServerRpcs_UnreliableCallsOverTheRateAreDropped) {
    ReplicationTypes types;
    // 클라이언트의 한도는 넓고 서버의 한도는 좁다.
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    bed.receiver.SetSettings({.maxPerSecond = 5.0});
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    for (int32 value = 0; value < 12; ++value) {
        mine.SendWave(value);
    }

    bed.Exchange();
    CHECK((bed.server.Get(object.root).log.Size() == 10));
    CHECK((bed.ReceiveDrops(NetRpcDrop::Rate) == 2 && bed.floods == 0 && bed.violations == 0));
}

// 크게 넘겨 계속 보내면 닫는다. 받아 둔 것도 돌리지 않는다.
TEST(NetServerRpcs_FloodingStopsTheConnection) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    Forger forger(bed);
    bed.On<RpcCommands>(object.id)->SendSlow(1);
    Forged slow = forger.Take();
    uint16 sequence = 0;
    const auto burst = [&](uint32 count) noexcept {
        for (uint32 call = 0; call < count; ++call) {
            slow.item.sequence = sequence++;
            CHECK(forger.Send(slow) == NetFrameOutcome::Accepted);
        }
    };
    burst(33);
    CHECK(bed.floods == 0);
    bed.now += 1'000 * RpcBed::MsNs;
    burst(33);
    CHECK((bed.floods == 1 && bed.lastRpc.EndsWith("Slow")));
    const uint64 received = bed.Got(StatRpcReceived);
    burst(10);
    CHECK((bed.floods == 1 && bed.Got(StatRpcReceived) == received));
    bed.Run();
    CHECK(bed.server.Get(object.root).log.IsEmpty());
    CHECK(bed.ReceiveDrops(NetRpcDrop::CallerGone) == 65);
    CHECK(bed.ReceiveDrops(NetRpcDrop::Rate) == 1);
}

TEST(NetServerRpcs_ARefusedCallStopsTheConnection) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto model = bed.Add<RpcModel>();
    const auto object = bed.Add<RpcCommands>();
    RpcModel& mine = *bed.On<RpcModel>(model.id);
    mine.SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 50);
    mine.SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 51); // CanAim이 거절한다
    mine.SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 1);
    bed.On<RpcCommands>(object.id)->SendStep(1);
    bed.Exchange();
    const RpcModel& theirs = bed.server.Get(model.root);
    CHECK((theirs.calls == 1 && theirs.lastPower == 50 && bed.refusals == 1));
    CHECK((bed.lastRpc.EndsWith("RequestAim") &&
           bed.ReceiveDrops(NetRpcDrop::ValidationFailed) == 1));
    CHECK((bed.ReceiveDrops(NetRpcDrop::CallerGone) == 2 && bed.violations == 0));
    CHECK(bed.server.Get(object.root).log.IsEmpty());
}

// 본문이 하는 일이 받는 쪽을 망가뜨리지 않는다.
TEST(NetServerRpcs_BodiesMayTearThingsDown) {
    ReplicationTypes types;
    for (const uint32 act : {0U, 1U, 2U}) {
        RpcBed bed(types);
        struct Shared {
            RpcBed* bed;
            NetObjectId id;
            uint32 act;
        };
        const auto object = bed.Add<RpcCommands>();
        const auto other = bed.Add<RpcCommands>();
        Shared shared{&bed, object.id, act};
        RpcCommands& theirs = bed.server.Get(object.root);
        theirs.hookUser = &shared;
        theirs.hook = [](RpcCommands&, int32, void* user) noexcept {
            const Shared& mine = *static_cast<Shared*>(user);
            if (mine.act == 0) {
                mine.bed->server.replication.Unregister(mine.id);
            } else if (mine.act == 1) {
                mine.bed->receiver.RemoveConnection(mine.bed->connection);
            } else {
                mine.bed->receiver.Clear();
            }
        };
        bed.On<RpcCommands>(object.id)->SendStep(1);
        bed.On<RpcCommands>(object.id)->SendStep(2);
        bed.On<RpcCommands>(other.id)->SendStep(3);
        bed.Exchange();
        CHECK(HasLog(theirs, {1}));
        CHECK(bed.server.Get(other.root).log.Size() == (act == 0 ? 1 : 0));
        CHECK(bed.ReceiveDrops(act == 0   ? NetRpcDrop::NoObject
                               : act == 1 ? NetRpcDrop::Disconnected
                                          : NetRpcDrop::WorldEnded) == (act == 0 ? 1 : 2));
        CHECK((bed.receiver.QueuedCount() == 0 && bed.receiver.HeldCount() == 0));
        if (act != 0) {
            // 같은 번호로 다시 들어올 수 있다. 순번은 처음부터다.
            CHECK(bed.receiver.AddConnection(bed.connection, bed.now));
        }
    }
}

// 대기열이 차면 받지 않은 것으로 하고, 돌고 나면 이어서 받는다.
TEST(NetServerRpcs_FullQueuesAskForAResend) {
    ReplicationTypes types;
    String text(types.allocator);
    LogCounter logs(types.allocator, &text);
    RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
    constexpr uint32 Objects = 10;
    RpcObject<RpcCommands> objects[Objects];
    for (RpcObject<RpcCommands>& object : objects) {
        object = bed.Add<RpcCommands>();
    }

    Forger forger(bed);
    bed.On<RpcCommands>(objects[0].id)->SendWave(1);
    const Forged wave = forger.Take();
    for (const RpcObject<RpcCommands>& object : objects) {
        for (int32 value = 0; value < 30; ++value) {
            bed.On<RpcCommands>(object.id)->SendStep(value);
        }
    }

    (void)bed.Carry();
    CHECK(bed.receiver.QueuedCount() == NetServerRpcs::MaxQueuedCalls);
    CHECK((bed.Got(StatRpcRetried) != 0 && bed.sender.PendingCalls() != 0));
    CHECK((logs.warnings == 1 && text.View().Contains("RpcCommands::Step does not fit")));
    // 비신뢰는 다시 오지 않으므로 버린다.
    CHECK(forger.Send(wave) == NetFrameOutcome::Accepted);
    CHECK(bed.ReceiveDrops(NetRpcDrop::Rate) == 1);
    for (uint32 turn = 0; turn < 4; ++turn) {
        bed.Run();
        CHECK(bed.receiver.QueuedCount() == 0);
        bed.now += 200 * RpcBed::MsNs;
        (void)bed.Carry();
    }

    bed.Run();
    CHECK(bed.sender.PendingCalls() == 0);
    for (const RpcObject<RpcCommands>& object : objects) {
        const RpcCommands& theirs = bed.server.Get(object.root);
        bool same = theirs.log.Size() == 30;
        for (int32 value = 0; same && value < 30; ++value) {
            same = theirs.log[static_cast<usize>(value)] == value;
        }

        CHECK(same);
    }

    CHECK((bed.violations == 0 && bed.floods == 0));
    CHECK((logs.warnings == 1 && logs.errors == 0));
}

// 짧은 항목이 큰 메모리로 풀려도 상한 안이다.
TEST(NetServerRpcs_UnpackedArgumentsAreBounded) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
    constexpr uint32 Objects = 8;
    RpcObject<RpcCommands> objects[Objects];
    for (RpcObject<RpcCommands>& object : objects) {
        object = bed.Add<RpcCommands>();
    }

    Array<WeakObjectRef<Object>> nothing(types.allocator);
    REQUIRE(nothing.TryResize(200));
    Forger forger(bed);
    bed.On<RpcCommands>(objects[0].id)->SendGather(nothing);
    Forged gather = forger.Take();
    CHECK(gather.item.length < 100 * 8);
    uint32 held = 0;
    uint32 refused = 0;
    for (const RpcObject<RpcCommands>& object : objects) {
        gather.item.object = object.id;
        for (uint16 sequence = 1; sequence < 32; ++sequence) {
            gather.item.sequence = sequence;
            (forger.Send(gather) == NetFrameOutcome::Accepted ? held : refused) += 1;
        }
    }

    // 원소 하나가 적어도 객체 번호와 부분을 갖는다.
    constexpr usize Least = 200 * sizeof(NetObjectReference);
    CHECK((held != 0 && refused != 0 && held * Least <= NetServerRpcs::MaxHeldBytes));
    CHECK(bed.receiver.HeldCount() == held);
    for (uint32 at = 0; at < Objects; ++at) {
        bed.server.replication.Unregister(objects[at].id);
    }

    bed.Run();
    CHECK((bed.receiver.HeldCount() == 0 && bed.ReceiveDrops(NetRpcDrop::NoObject) == held));
}

// 큰 인자도 붙잡는 양에 상한이 있다. 비어 있으면 하나는 언제나 받는다.
TEST(NetServerRpcs_HeldBytesAreBounded) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
    constexpr uint32 Objects = 8;
    RpcObject<RpcCommands> objects[Objects];
    for (RpcObject<RpcCommands>& object : objects) {
        object = bed.Add<RpcCommands>();
    }

    Forger forger(bed);
    bed.On<RpcCommands>(objects[0].id)->SendUpload(BytesOf(types.allocator, 1'000));
    Forged blob = forger.Take();
    uint32 held = 0;
    uint32 refused = 0;
    for (const RpcObject<RpcCommands>& object : objects) {
        blob.item.object = object.id;
        // 0은 오지 않는다.
        for (uint16 sequence = 1; sequence < 32; ++sequence) {
            blob.item.sequence = sequence;
            (forger.Send(blob) == NetFrameOutcome::Accepted ? held : refused) += 1;
        }
    }

    CHECK((bed.receiver.HeldCount() == held && held >= 40));
    CHECK((held * 1'000 <= NetServerRpcs::MaxHeldBytes && refused != 0));
    CHECK(bed.Got(StatRpcRetried) == refused);

    // 앞의 것은 붙잡는 상한에 걸리지 않는다. 그것이 와야 풀린다.
    blob.item.object = objects[0].id;
    blob.item.sequence = 0;
    CHECK(forger.Send(blob) == NetFrameOutcome::Accepted);
    CHECK((bed.receiver.QueuedCount() == 32 && bed.receiver.HeldCount() == held - 31));
    bed.Run();
    CHECK(bed.server.Get(objects[0].root).log.Size() == 32);
    CHECK((bed.receiver.QueuedCount() == 0 && bed.floods == 0));
    // 없어진 객체가 붙잡던 것은 돌 때마다 하나씩 살펴 놓는다.
    bed.server.replication.Unregister(objects[1].id);
    for (uint32 turn = 0; turn < 3; ++turn) {
        bed.Run();
    }

    CHECK(bed.ReceiveDrops(NetRpcDrop::NoObject) != 0);
}

// 붙잡은 것이 한꺼번에 풀려도 대기열은 상한 안이다. 풀어 주는 것의 내용이 있든 없든 같다.
TEST(NetServerRpcs_ReleasedCallsStayInTheLimits) {
    enum class Head : uint8 {
        Empty,
        Live,
        NoPart
    };
    ReplicationTypes types;
    for (const Head head : {Head::Empty, Head::Live, Head::NoPart}) {
        RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
        const auto object = bed.Add<RpcCommands>();
        Forger forger(bed);
        bed.On<RpcCommands>(object.id)->SendStep(1);
        Forged step = forger.Take();
        Forged first = step;
        if (head == Head::Empty) {
            first.item.live = false;
            first.item.length = 0;
        } else if (head == Head::NoPart) {
            first.item.part = 200;
        }

        uint16 begin = 0;
        const auto fill = [&]() noexcept {
            for (uint16 offset = 1; offset < NetRpcWindow; ++offset) {
                step.item.sequence = static_cast<uint16>(begin + offset);
                CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
            }

            first.item.sequence = begin;
            return forger.Send(first);
        };
        uint32 turns = 0;
        while (turns < 20 && fill() == NetFrameOutcome::Accepted) {
            begin = static_cast<uint16>(begin + NetRpcWindow);
            ++turns;
            CHECK(bed.receiver.QueuedCount() <= NetServerRpcs::MaxQueuedCalls);
        }

        CHECK(turns == NetServerRpcs::MaxQueuedCalls / NetRpcWindow);
        CHECK(bed.receiver.HeldCount() == NetRpcWindow - 1);
        CHECK(forger.Send(first) == NetFrameOutcome::Retry);
        // 대기열이 돌면 이어진다. 잃거나 두 번 도는 것이 없다.
        bed.now += 1'000 * RpcBed::MsNs;
        bed.Run();
        CHECK(forger.Send(first) == NetFrameOutcome::Accepted);
        bed.now += 1'000 * RpcBed::MsNs;
        bed.Run();
        const uint32 each = NetRpcWindow - (head == Head::Live ? 0 : 1);
        for (uint32 turn = 0; turn < 40 && bed.receiver.QueuedCount() != 0; ++turn) {
            bed.now += 1'000 * RpcBed::MsNs;
            bed.Run();
        }

        CHECK((bed.receiver.QueuedCount() == 0 && bed.receiver.HeldCount() == 0));
        CHECK(bed.server.Get(object.root).log.Size() == usize{turns + 1} * each);
        CHECK((bed.floods == 0 && bed.violations == 0));
    }
}

// 붙잡은 것의 byte도 함께 본다. 대기열이 비었으면 하나의 묶음은 받는다.
TEST(NetServerRpcs_ReleasedBytesStayInTheLimits) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
    const auto object = bed.Add<RpcCommands>();
    Forger forger(bed);
    Array<WeakObjectRef<Object>> none(types.allocator);
    REQUIRE(none.TryResize(200));
    bed.On<RpcCommands>(object.id)->SendGather(none);
    Forged gather = forger.Take();
    Forged empty = gather;
    empty.item.live = false;
    empty.item.length = 0;
    uint16 begin = 0;
    uint32 accepted = 0;
    for (uint32 turn = 0; turn < 10; ++turn) {
        for (uint16 offset = 1; offset < NetRpcWindow; ++offset) {
            gather.item.sequence = static_cast<uint16>(begin + offset);
            CHECK(forger.Send(gather) == NetFrameOutcome::Accepted);
        }

        empty.item.sequence = begin;
        if (forger.Send(empty) != NetFrameOutcome::Accepted) {
            break;
        }

        ++accepted;
        begin = static_cast<uint16>(begin + NetRpcWindow);
    }

    // 묶음 하나가 50 KiB 남짓이다. 수로는 여덟 묶음이 들어간다.
    CHECK((accepted >= 1 && accepted < 4));
    bed.Run();
    CHECK(bed.receiver.QueuedCount() < NetServerRpcs::MaxQueuedCalls);
}

// 내용이 없는 순번은 메모리를 쓰지 않고, 어떤 차례로 와도 뒤를 풀어 준다.
TEST(NetServerRpcs_EmptySequencesOnlyMoveTheOrder) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    Forger forger(bed);
    bed.On<RpcCommands>(object.id)->SendStep(1);
    Forged step = forger.Take();
    step.item.sequence = 7;
    CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    Forged empty = step;
    empty.item.live = false;
    empty.item.length = 0;
    failing.FailFromAttempt(1);
    for (const uint16 sequence : {31, 3, 1, 6, 2, 5, 9, 4, 8}) {
        empty.item.sequence = sequence;
        CHECK(forger.Send(empty) == NetFrameOutcome::Accepted);
        CHECK(forger.Send(empty) == NetFrameOutcome::Accepted); // 겹쳐 온 것이다
    }

    failing.DisableFailure();
    CHECK((bed.Got(StatRpcEmpty) == 9 && bed.Got(StatRpcDuplicate) == 9));
    CHECK((bed.receiver.HeldCount() == 1 && bed.receiver.QueuedCount() == 0));
    step.item.sequence = 0;
    CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    CHECK((bed.receiver.HeldCount() == 0 && bed.receiver.QueuedCount() == 2));
    // 다음은 10이다. 9까지는 이미 받았다.
    for (const uint16 sequence : {9, 10}) {
        step.item.sequence = sequence;
        CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    }

    CHECK((bed.receiver.QueuedCount() == 3 && bed.Got(StatRpcDuplicate) == 10));
    // 31은 이미 왔으므로 11부터 30까지 채우면 32가 바로 돈다.
    for (uint16 sequence = 11; sequence < 31; ++sequence) {
        empty.item.sequence = sequence;
        CHECK(forger.Send(empty) == NetFrameOutcome::Accepted);
    }

    step.item.sequence = 32;
    CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    CHECK((bed.receiver.HeldCount() == 0 && bed.receiver.QueuedCount() == 4));
    bed.Run();
    CHECK(HasLog(bed.server.Get(object.root), {1, 1, 1, 1}));
}

// 무엇을 부르는지 모를 항목만 보내도 넘친 것으로 센다.
TEST(NetServerRpcs_EveryItemCountsAsTraffic) {
    ReplicationTypes types;
    for (const uint32 kind : {0U, 1U, 2U}) {
        RpcBed bed(types);
        const auto object = bed.Add<RpcCommands>();
        const auto other = bed.Add<RpcCommands>({.owned = false});
        bed.receiver.SetSettings({.maxPerSecond = 5.0});
        Forger forger(bed);
        bed.On<RpcCommands>(object.id)->SendStep(1);
        Forged item = forger.Take();
        item.item.object = other.id;
        item.item.stream = bed.server.replication.RpcPeerOf(bed.connection, other.id).stream;
        if (kind == 0) { // 소유하지 않은 객체의 빈 순번
            item.item.live = false;
            item.item.length = 0;
        } else if (kind == 1) { // 지난 회차
            item.item.stream += 1;
        } else { // 없는 객체
            item.item.object = NetObjectId(other.id.Index() + 50, 1);
        }

        uint16 sequence = 0;
        const auto burst = [&](uint32 count) noexcept {
            for (uint32 call = 0; call < count; ++call) {
                item.item.sequence = sequence++;
                CHECK(forger.Send(item) == NetFrameOutcome::Accepted);
            }
        };
        // 초당 5개의 4배와 한꺼번에 오는 10개다.
        burst(40);
        bed.now += 1'000 * RpcBed::MsNs;
        burst(30);
        CHECK(bed.floods == 0);
        burst(1);
        CHECK((bed.floods == 1 && bed.lastRpc.IsEmpty() && bed.violations == 0));
        const uint64 received = bed.Got(StatRpcReceived);
        burst(5);
        CHECK((bed.floods == 1 && bed.Got(StatRpcReceived) == received));
    }
}

// 위반으로 닫았으면 같은 frame의 나머지를 읽지 않는다.
TEST(NetServerRpcs_ClosingStopsTheFrame) {
    ReplicationTypes types;
    RpcBed bed(types);
    bed.allowedViolations = 3;
    const auto object = bed.Add<RpcCommands>();
    Forger forger(bed);
    bed.On<RpcCommands>(object.id)->SendWave(1);
    const Forged wave = forger.Take();
    Forged broken = wave;
    broken.item.number = 200;
    forger.Begin();
    for (uint32 item = 0; item < 50; ++item) {
        forger.Add(broken);
    }

    forger.Add(wave);
    CHECK(forger.End() == NetFrameOutcome::Accepted);
    CHECK((bed.violations == 4 && bed.Got(StatRpcReceived) == 4));
    CHECK(forger.Send(wave) == NetFrameOutcome::Accepted);
    bed.Run();
    CHECK((bed.server.Get(object.root).log.IsEmpty() && bed.receiver.QueuedCount() == 0));
}

// 빈도를 기다리는 것이 있는 동안 객체가 범위를 벗어나도 순서는 그대로다.
TEST(NetServerRpcs_LeavingTheScopeKeepsTheOrder) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    const NetGroupId team = bed.server.replication.AddGroup("Team").Value();
    CHECK(bed.server.replication.SetGroupMember(team, bed.connection, true));
    CHECK(bed.server.replication.SetObjectGroup(object.id, team));
    bed.Sync();
    Forger forger(bed);
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    mine.SendSlow(0);
    Forged slow = forger.Take();
    mine.SendStep(100);
    Forged step = forger.Take();
    for (uint16 sequence = 0; sequence < 4; ++sequence) {
        slow.item.sequence = sequence;
        CHECK(forger.Send(slow) == NetFrameOutcome::Accepted);
    }

    step.item.sequence = 4;
    CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    bed.Run();
    CHECK(HasLog(bed.server.Get(object.root), {0, 0}));
    CHECK(bed.server.replication.SetGroupMember(team, bed.connection, false));
    bed.Sync();
    for (uint32 turn = 0; turn < 4; ++turn) {
        bed.Run();
    }

    // 소유자는 그대로이므로 시간이 되면 이어서 돈다.
    CHECK(HasLog(bed.server.Get(object.root), {0, 0}));
    for (uint32 turn = 0; turn < 3; ++turn) {
        bed.now += 501 * RpcBed::MsNs;
        bed.Run();
    }

    CHECK(HasLog(bed.server.Get(object.root), {0, 0, 0, 0, 100}));
    CHECK(bed.receiver.QueuedCount() == 0);
}

// 붙잡은 것을 놓으면 그 자리를 다시 쓴다.
TEST(NetServerRpcs_ReleasedBytesAreUsedAgain) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
    const auto object = bed.Add<RpcCommands>();
    Forger forger(bed);
    bed.On<RpcCommands>(object.id)->SendUpload(BytesOf(types.allocator, 1'000));
    Forged blob = forger.Take();
    uint16 next = 0;
    for (uint32 round = 0; round < 6; ++round) {
        for (uint16 ahead = 31; ahead != 0; --ahead) {
            blob.item.sequence = static_cast<uint16>(next + ahead);
            CHECK(forger.Send(blob) == NetFrameOutcome::Accepted);
        }

        // 붙잡아 둔 것이 겹쳐 와도 하나다.
        CHECK(forger.Send(blob) == NetFrameOutcome::Accepted);
        CHECK((bed.receiver.HeldCount() == 31 && bed.Got(StatRpcDuplicate) == round + 1));
        blob.item.sequence = next;
        CHECK(forger.Send(blob) == NetFrameOutcome::Accepted);
        next = static_cast<uint16>(next + 32);
        CHECK((bed.receiver.HeldCount() == 0 && bed.receiver.QueuedCount() == 32));
        bed.Run();
    }

    CHECK((bed.server.Get(object.root).log.Size() == 6 * 32 && bed.Got(StatRpcRetried) == 0));
}

// 흐름이 바뀌면 순번은 처음부터다. 앞의 흐름에서 붙잡던 것은 버린다.
TEST(NetServerRpcs_NewStreamsStartOver) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>({.filter = NetObjectFilter::OwnerOnly});
    for (int32 value = 0; value < 3; ++value) {
        bed.On<RpcCommands>(object.id)->SendStep(value);
    }

    bed.Exchange();
    Forger forger(bed);
    bed.On<RpcCommands>(object.id)->SendStep(3);
    Forged step = forger.Take();
    step.item.sequence = 5;
    CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    CHECK(bed.receiver.HeldCount() == 1);
    // 도는 일 없이 나갔다 들어온다.
    bed.Own(object.id, false);
    bed.Sync();
    bed.Own(object.id, true);
    bed.Sync();
    CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    CHECK(bed.ReceiveDrops(NetRpcDrop::StaleEpoch) == 1);
    // 새로 부르지 않아도 붙잡던 것을 놓는다.
    CHECK(bed.receiver.HeldCount() == 1);
    bed.Run();
    CHECK((bed.receiver.HeldCount() == 0 && bed.ReceiveDrops(NetRpcDrop::StaleEpoch) == 2));
    bed.On<RpcCommands>(object.id)->SendStep(4);
    bed.Exchange();
    CHECK(HasLog(bed.server.Get(object.root), {0, 1, 2, 4}));
    CHECK((bed.receiver.HeldCount() == 0 && bed.ReceiveDrops(NetRpcDrop::StaleEpoch) == 2));
    CHECK(bed.violations == 0);
}

// 받지 못해 다시 보내게 한 것은 빈도에 세지 않는다. 정상인 상대를 우리가 되풀이시켜 닫지 않는다.
TEST(NetServerRpcs_RetriesAreNotFloods) {
    ReplicationTypes types;
    RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
    const auto object = bed.Add<RpcCommands>();
    const auto other = bed.Add<RpcCommands>();
    Forger forger(bed);
    bed.On<RpcCommands>(other.id)->SendSlow(1);
    const Forged slow = forger.Take();
    bed.On<RpcCommands>(object.id)->SendStep(1);
    Forged step = forger.Take();
    for (uint32 sequence = 0; sequence < NetServerRpcs::MaxQueuedCalls; ++sequence) {
        step.item.sequence = static_cast<uint16>(sequence);
        CHECK(forger.Send(step) == NetFrameOutcome::Accepted);
    }

    // 한도(32)를 넘게, 두 구간을 이어서 되풀이한다.
    for (uint32 turn = 0; turn < 100; ++turn) {
        CHECK(forger.Send(slow) == NetFrameOutcome::Retry);
        bed.now += 20 * RpcBed::MsNs;
    }

    CHECK((bed.floods == 0 && bed.Got(StatRpcRetried) == 100));
    bed.Run();
    CHECK(forger.Send(slow) == NetFrameOutcome::Accepted);
    bed.Run();
    CHECK(HasLog(bed.server.Get(other.root), {1}));
}

// 메모리가 없어 미룬 것이 빈도를 쓰지 않는다.
TEST(NetServerRpcs_PostponedCallsKeepTheirRate) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    mine.SendSlow(1);
    mine.SendSlow(2);
    CHECK(bed.Carry() == 1);
    for (uint32 turn = 0; turn < 5; ++turn) {
        failing.FailFromAttempt(1);
        bed.Run();
        failing.DisableFailure();
        CHECK(bed.receiver.QueuedCount() == 2);
    }

    bed.Run();
    CHECK(HasLog(bed.server.Get(object.root), {1, 2}));
    CHECK(bed.Got(StatRpcDeferredRate) == 0);
}

// 할당이 어디에서 실패해도 신뢰 RPC는 다시 와서 정확히 한 번 돈다. 비신뢰는 잃을 수 있다.
TEST(NetServerRpcs_ReadingRetriesWithoutMemory) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    for (const bool reliable : {true, false}) {
        uint32 failures = 0;
        bool finished = false;
        for (uint64 attempt = 1; !finished && attempt < 200; ++attempt) {
            RpcBed bed(types);
            const auto object = bed.Add<RpcCommands>();
            RpcCommands& mine = *bed.On<RpcCommands>(object.id);
            RpcCommands& theirs = bed.server.Get(object.root);
            RpcPacket packets[2];
            for (RpcPacket& packet : packets) {
                if (reliable) {
                    mine.SendUpload(BytesOf(types.allocator, 60));
                } else {
                    mine.SendWave(60);
                }

                bed.sender.BeginPass(bed.now, &bed.client.stats);
                bed.Write(packet);
            }

            // 뒤의 것이 먼저 와서 붙잡는 길도 지난다.
            failing.FailOnAttempt(attempt);
            (void)bed.Read(packets[1]);
            (void)bed.Read(packets[0]);
            finished = failing.Attempts() < attempt;
            failing.DisableFailure();
            const uint32 refused = (packets[0].refused ? 1 : 0) + (packets[1].refused ? 1 : 0);
            const uint64 dropped = bed.ReceiveDrops(NetRpcDrop::NoMemory);
            CHECK(refused + dropped == (finished ? 0 : 1));
            CHECK((!reliable || dropped == 0));
            CHECK((bed.violations == 0 && bed.IsBalanced()));
            failures += finished ? 0 : 1;
            for (const RpcPacket& packet : packets) {
                bed.Resolve(packet, !packet.refused);
            }

            bed.Exchange();
            CHECK(theirs.log.Size() == (reliable ? 2 : 2 - refused - dropped));
            CHECK((!reliable || HasLog(theirs, {60, 60})));
        }

        CHECK((finished && failures >= 4));
    }
}

// 도는 동안 메모리가 없으면 신뢰 RPC는 남고, 앞의 것보다 뒤의 것이 먼저 돌지 않는다.
TEST(NetServerRpcs_RunningRetriesWithoutMemory) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    uint32 failures = 0;
    uint32 postponed = 0;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 60; ++attempt) {
        RpcBed bed(types);
        const auto object = bed.Add<RpcCommands>();
        RpcCommands& mine = *bed.On<RpcCommands>(object.id);
        RpcCommands& theirs = bed.server.Get(object.root);
        mine.SendUpload(BytesOf(types.allocator, 60));
        mine.SendStep(1);
        mine.SendWave(2);
        CHECK(bed.Carry() == 1);
        failing.FailOnAttempt(attempt);
        bed.Run();
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        postponed += bed.receiver.QueuedCount() != 0 ? 1 : 0;
        CHECK((bed.IsBalanced() && bed.violations == 0));
        bed.Run();
        const uint64 lost = bed.ReceiveDrops(NetRpcDrop::NoMemory);
        CHECK((bed.receiver.QueuedCount() == 0 && theirs.log.Size() == 3 - lost));
        // 신뢰 RPC는 순서대로 하나씩 돌았다.
        Array<int32> reliable(types.allocator);
        for (const int32 value : theirs.log) {
            if (value != 2) {
                CHECK(reliable.TryPushBack(value));
            }
        }

        CHECK((reliable.Size() == 2 && reliable[0] == 60 && reliable[1] == 1));
        failures += finished ? 0 : 1;
    }

    CHECK((finished && failures >= 3 && postponed >= 2));
}

// 아무 bit나 보내도 멈추거나 넘치지 않고, 셈이 맞다.
TEST(NetServerRpcs_RandomBytesAreHarmless) {
    ReplicationTypes types;
    RandomStream random(0x5250'4331);
    for (uint32 round = 0; round < 40; ++round) {
        RpcBed bed(types);
        const auto object = bed.Add<RpcCommands>();
        const auto model = bed.Add<RpcModel>();
        const auto other = bed.Add<RpcCommands>({.owned = false});
        Forger forger(bed);
        const SoftObjectRef<> none(types.allocator);
        RpcCommands& mine = *bed.On<RpcCommands>(object.id);
        Forged forged[5];
        mine.SendStep(1);
        forged[0] = forger.Take();
        mine.SendUpload(BytesOf(types.allocator, 40));
        forged[1] = forger.Take();
        mine.SendPoint(WeakObjectRef<Object>(bed.client.replication.Store().Object(
                           bed.client.replication.StateOf(other.id, 0))),
                       {}, ClassRef<ReplicatedModel>::Of<ReplicatedModel>(), none);
        forged[2] = forger.Take();
        mine.SendWave(2);
        forged[3] = forger.Take();
        bed.On<RpcModel>(model.id)->SendRequestAim(Vec3(1.0F, 0.0F, 0.0F), 3);
        forged[4] = forger.Take();
        for (uint32 frame = 0; frame < 200 && !bed.gone; ++frame) {
            uint8 bytes[300]{};
            usize size = 0;
            if (random.NextUInt32() % 4 == 0) {
                size = random.NextUInt32() % sizeof(bytes);
                for (usize at = 0; at < size; ++at) {
                    bytes[at] = static_cast<uint8>(random.NextUInt32());
                }
            } else {
                // 맞는 것에서 몇 bit를 뒤집는다.
                forger.Begin();
                for (uint32 item = random.NextUInt32() % 3 + 1; item != 0; --item) {
                    Forged picked = forged[random.NextUInt32() % 5];
                    picked.item.sequence = static_cast<uint16>(random.NextUInt32() % 64);
                    forger.Add(picked);
                }

                forger.Bits().WriteBool(false);
                const Span<const uint8> made = forger.Bits().View();
                size = made.Size() < sizeof(bytes) ? made.Size() : sizeof(bytes);
                for (usize at = 0; at < size; ++at) {
                    bytes[at] = made[at];
                }

                for (uint32 flips = random.NextUInt32() % 4; flips != 0 && size != 0; --flips) {
                    const uint32 bit = random.NextUInt32() % static_cast<uint32>(size * 8);
                    bytes[bit / 8] = static_cast<uint8>(bytes[bit / 8] ^ (1U << (bit % 8)));
                }
            }

            (void)bed.ReadBytes(Span<const uint8>(bytes, size));
            CHECK(bed.receiver.QueuedCount() <= NetServerRpcs::MaxQueuedCalls);
            CHECK(bed.receiver.HeldCount() <= 3 * 32);
            if (frame % 8 == 0) {
                bed.now += 100 * RpcBed::MsNs;
                bed.Run();
            }
        }

        CHECK(bed.IsBalanced());
        // 소유하지 않은 객체는 돌지 않았다.
        CHECK(bed.server.Get(other.root).log.IsEmpty());
    }
}

// 값마다 정해진 시각이다. 이웃한 둘은 같다.
RpcTime TimeOfValue(int32 value) noexcept {
    const auto pair = static_cast<uint64>(value < 0 ? 200 : value / 2);
    return {.tick = 10 + pair % 80,
            .fraction = static_cast<float>(pair % 4) * 0.25F,
            .viewTick = pair % 3 == 0 ? 0 : 5 + pair % 80,
            .viewFraction = pair % 3 == 0 ? 0.0F : 0.5F};
}

// 연결은 패킷을 번호 순으로만 넘긴다. 앞 번호가 늦으면 잃은 것이다. 잃고 ACK가 사라져 겹쳐도,
// 소유와 범위가 바뀌어도, 신뢰 RPC는 부른 순서로 많아야 한 번 돈다. 보낸 쪽이 확정됐다고 한 것은
// 모두 서버가 받은 것이다.
TEST(NetServerRpcs_RandomDeliveryKeepsTheRules) {
    ReplicationTypes types;
    for (uint64 seed = 1; seed <= 30; ++seed) {
        RandomStream random(seed * 7'919);
        RpcBed bed(types, {.settings = {.maxPerSecond = 1.0e6, .maxBytesPerSecond = 1.0e9}});
        constexpr uint32 Objects = 3;
        RpcObject<RpcCommands> objects[Objects];
        bool owned[Objects] = {true, true, true};
        int32 next[Objects] = {};
        for (uint32 at = 0; at < Objects; ++at) {
            objects[at] = bed.Add<RpcCommands>(
                {.filter = at == 2 ? NetObjectFilter::OwnerOnly : NetObjectFilter::Always});
            bed.server.Get(objects[at].root).hook = [](RpcCommands&, int32 value, void*) noexcept {
                const rocks::detail::RpcCall* call = rocks::detail::RpcScope::Current();
                CHECK((call != nullptr && call->time == TimeOfValue(value)));
            };
        }

        Array<RpcPacket> flying(types.allocator);
        // 앞에서부터 하나를 끝낸다.
        const auto land = [&]() noexcept {
            const uint32 fate = random.NextUInt32() % 10;
            RpcPacket& packet = flying[0];
            if (fate >= 2) {
                CHECK(bed.Read(packet) != NetFrameOutcome::Rejected);
            }

            // 닿았지만 ACK가 사라지기도 한다.
            bed.Resolve(packet, fate >= 3 && !packet.refused);
            CHECK(flying.TryRemoveAt(0));
        };
        for (uint32 turn = 0; turn < 400; ++turn) {
            bed.now += 10 * RpcBed::MsNs;
            const uint32 pick = random.NextUInt32() % Objects;
            if (RpcCommands* mine = bed.client.Get<RpcCommands>(objects[pick].id)) {
                for (uint32 calls = random.NextUInt32() % 4; calls != 0; --calls) {
                    if (random.NextUInt32() % 4 == 0) {
                        bed.sender.SetTime(TimeOfValue(-1));
                        mine->SendWave(-1);
                    } else {
                        bed.sender.SetTime(TimeOfValue(next[pick]));
                        mine->SendStep(next[pick]);
                        next[pick] += bed.last.drop == NetRpcDrop::None ? 1 : 0;
                    }
                }
            }

            REQUIRE(!bed.sender.HasOverflowed());
            if (random.NextUInt32() % 20 == 0) {
                owned[pick] = !owned[pick];
                bed.Own(objects[pick].id, owned[pick]);
                bed.server.Pass(); // 상대는 아직 모른다
            }

            if (random.NextUInt32() % 8 == 0) {
                // 상대가 안 것을 서버가 알 때에는 그 앞의 패킷이 모두 끝나 있다.
                while (!flying.IsEmpty()) {
                    land();
                }

                bed.Sync();
            }

            bed.sender.BeginPass(bed.now, &bed.client.stats);
            RpcPacket packet;
            // 좁은 것은 부른 때까지 실으면 RPC 하나가 겨우 들어간다.
            bed.Write(packet, 65 + random.NextUInt32() % 200);
            if (packet.bytes != 0) {
                CHECK(flying.TryPushBack(packet));
            }

            while (!flying.IsEmpty() && (flying.Size() > 6 || random.NextUInt32() % 3 == 0)) {
                land();
            }

            if (random.NextUInt32() % 3 == 0) {
                bed.Run();
            }
        }

        while (!flying.IsEmpty()) {
            land();
        }

        for (uint32 turn = 0; turn < 5; ++turn) {
            bed.now += 100 * RpcBed::MsNs;
            bed.Sync();
            bed.Exchange(1'100);
        }

        CHECK((bed.sender.PendingCalls() == 0 && bed.receiver.HeldCount() == 0));
        CHECK((bed.violations == 0 && bed.floods == 0 && bed.IsBalanced()));
        uint64 ran = 0;
        for (const RpcObject<RpcCommands>& object : objects) {
            int32 before = -1;
            bool ordered = true;
            for (const int32 value : bed.server.Get(object.root).log) {
                if (value >= 0) {
                    ordered = ordered && value > before;
                    before = value;
                    ++ran;
                }
            }

            CHECK(ordered);
        }

        CHECK(ran > 100);
        // 무엇을 겪었어도 다시 소유하면 부를 수 있다.
        for (const RpcObject<RpcCommands>& object : objects) {
            bed.Own(object.id, true);
            bed.Sync();
            const usize before = bed.server.Get(object.root).log.Size();
            bed.sender.SetTime(TimeOfValue(1'000'000));
            bed.On<RpcCommands>(object.id)->SendStep(1'000'000);
            bed.Exchange();
            CHECK(bed.server.Get(object.root).log.Size() == before + 1);
            ++ran;
        }

        CHECK(ran <= bed.Sent(StatRpcConfirmed) + bed.SendDrops(NetRpcDrop::StaleEpoch) +
                         bed.SendDrops(NetRpcDrop::ObjectGone) +
                         bed.SendDrops(NetRpcDrop::NotOwner));
    }
}

} // namespace net_server_rpcs_tests_file
} // namespace rocks::net::test
