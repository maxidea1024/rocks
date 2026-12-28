#include "NetRpcTextTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetRpcMeter.h>
#include <NetReplication/NetStateText.h>

// RPC가 어디로 갔고 무엇을 기다리는지 알리는 것이다(Docs/Design/GameNetworking 8.19절).
namespace rocks::net::test {
namespace net_rpc_diagnostics_tests_file {

using namespace reflection_fixture;
using namespace rpc_text;

constexpr uint64 MsNs = RpcEventBed::MsNs;
constexpr StringView Stuck = "have not moved for";

// text에 있는 word의 수다.
usize CountOf(StringView text, StringView word) noexcept {
    usize count = 0;
    for (usize at = 0; at + word.ByteCount() <= text.ByteCount(); ++at) {
        count += StringView(text.Data() + at, word.ByteCount()) == word ? 1 : 0;
    }

    return count;
}

// 로그를 모은다. 볼 때마다 비운다.
struct Heard {
    explicit Heard(ReplicationTypes& types) noexcept
        : text(types.allocator), logs(types.allocator, &text) {
    }

    // 앞에 부른 뒤로 word가 나온 수다.
    usize Take(StringView word) noexcept {
        const usize count = CountOf(text.View(), word);
        text.Clear();
        return count;
    }

    String text;
    LogCounter logs;
};

Text RpcText(const NetRpcMeter& meter, StringView name, usize maxLines = 40) noexcept {
    Text text;
    CHECK(meter.Describe(name, text.out, nullptr, nullptr, maxLines));
    return text;
}

void Show(RpcEventBed& bed, const RpcEventBed::Object& object, ObjectHandle other) noexcept {
    const SoftObjectRef<> none(NetAllocator());
    bed.Server(object).SendShow(WeakObjectRef<Object>(other), Name(), {}, none);
}

// 이 설정이면 신뢰 RPC가 하나도 돌지 못한다. 받는 것은 막지 않는다.
NetRpcSettings NeverRuns() noexcept {
    return {.maxPerSecond = 0.001, .maxBytesPerSecond = 0.001};
}

TEST(NetRpcMeter_SaysWhereEachRpcWent) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.clients = 2});
    const auto object = bed.Add({.owner = 0});
    const NetRpcMeter& sent = bed.server.replication.RpcMeter();
    CHECK((RpcText(sent, {}).Has("never used") && !RpcText(sent, {}).Has("RpcEvents::")));

    for (int32 value = 1; value <= 3; ++value) {
        bed.Server(object).SendTell(value);
    }

    bed.Server(object).SendTellOthers(4);
    for (uint32 turn = 0; turn < NetRpcOutbox::MaxUnreliable + 2; ++turn) {
        bed.Server(object).SendFlash(5);
    }

    TestPacket lost;
    bed.Pass();
    bed.Write(lost);
    bed.Resolve(lost, false);
    (void)bed.Sync();
    bed.Drain(0);
    bed.Drain(1);

    // 많은 것부터다.
    const Text all = RpcText(sent, {});
    CHECK((all.Has("RpcEvents::Tell\n") && all.Has("(4 unreliable_expired)")));
    const StringView lines = all.out.View();
    CHECK(lines.Find("RpcEvents::Flash") < lines.Find("RpcEvents::Tell\n"));
    CHECK(lines.Find("RpcEvents::Tell\n") < lines.Find("RpcEvents::TellOthers"));

    // 앞부분만 주면 그것으로 시작하는 것 모두다.
    const Text tells = RpcText(sent, "RpcEvents::Tell");
    CHECK((tells.Has("RpcEvents::Tell\n") && tells.Has("RpcEvents::TellOthers\n")));
    CHECK((tells.Has("to connections: 6, confirmed 6") && tells.Has("resent 3")));
    CHECK(!tells.Has("RpcEvents::Flash"));
    CHECK(RpcText(sent, "RpcEvents::Flash").Has("not sent: unreliable_expired 4"));
    const NetRpcMeter& got = bed.Client(0).replication.RpcMeter();
    CHECK(RpcText(got, "RpcEvents::Tell").Has("received 3, ran 3"));

    Text none;
    CHECK(sent.Describe("Door::Open", none.out).Error() == ErrorCode::NotFound);
    CHECK(none.out.View().IsEmpty());
    // 넘은 것은 수만 적는다.
    const Text few = RpcText(sent, {}, 1);
    CHECK((few.Has("RpcEvents::Flash") && !few.Has("RpcEvents::Tell") && few.Has("2 more")));
}

// 빈도의 한도에 얼마나 다가갔는지와, 한도로 버린 수다.
TEST(NetRpcMeter_SaysHowCloseTheRateIs) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    mine.SendSlow(1);
    const NetRpcMeter& sent = bed.client.replication.RpcMeter();
    CHECK(RpcText(sent, "RpcCommands::Slow").Has("at most 50%"));
    mine.SendSlow(2);
    mine.SendSlow(3);
    CHECK(bed.last.drop == NetRpcDrop::Rate);
    CHECK(RpcText(sent, "RpcCommands::Slow").Has("at most 100%"));
    bed.Exchange();
    CHECK(RpcText(bed.server.replication.RpcMeter(), "RpcCommands::Slow").Has("received 2, ran 2"));
}

// 같은 것이 5 s 그대로일 때 한 번만 알린다. 앞이 바뀐 뒤 다시 막히면 새로 알린다.
TEST(NetRpcStalls_ServerTellsWhatDoesNotMove) {
    ReplicationTypes types;
    Heard heard(types);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.Server(object).SendTell(1);
    bed.Server(object).SendTell(2);
    TestPacket first;
    bed.Pass();
    bed.Write(first);
    CHECK(ServerText(bed, object.id)
              .Has("RPCs to it: next 2, 0 RpcEvents::Tell (sent, not "
                   "confirmed), 1 RpcEvents::Tell (sent, not confirmed)"));
    bed.now += 4'999 * MsNs;
    bed.Pass();
    CHECK(heard.Take(Stuck) == 0);
    bed.now += MsNs;
    bed.Pass();
    CHECK(heard.text.View().Contains("2 reliable RPCs of object"));
    CHECK(heard.text.View().Contains(
        "have not moved for 5.0 s. The first is RpcEvents::Tell: sent, not confirmed"));
    CHECK(heard.Take(Stuck) == 1);
    CHECK(ServerText(bed, object.id).Has("; the first for 5.0 s"));
    bed.now += 60'000 * MsNs;
    bed.Pass();
    CHECK(heard.Take(Stuck) == 0);

    // 잃었다. 이제 실을 차례를 기다린다.
    bed.Resolve(first, false);
    CHECK(ServerText(bed, object.id).Has("0 RpcEvents::Tell (waits for room in a packet)"));
    bed.Drain();
    CHECK(ServerText(bed, object.id).Has("RPCs to it: next 2, nothing"));
    bed.Server(object).SendTell(3);
    TestPacket second;
    bed.Pass();
    bed.Write(second);
    bed.now += 5'000 * MsNs;
    bed.Pass();
    CHECK(heard.Take("1 reliable RPCs of object") == 1);
    bed.Resolve(second, false);
    bed.Drain();
    CHECK(heard.Take(Stuck) == 0);
}

// 막힌 객체가 여럿이면 연결마다 10 s에 하나다. 쓰지 않은 수는 뒤에 적는다.
TEST(NetRpcStalls_ManyObjectsTellOnce) {
    ReplicationTypes types;
    Heard heard(types);
    RpcEventBed bed(types);
    const auto one = bed.Add();
    const auto two = bed.Add();
    const auto three = bed.Add();
    for (const auto* object : {&one, &two, &three}) {
        bed.Server(*object).SendTell(1);
    }

    TestPacket packet;
    bed.Pass();
    bed.Write(packet);
    bed.now += 5'000 * MsNs;
    bed.Pass();
    CHECK(heard.Take(Stuck) == 1);
    bed.now += 9'999 * MsNs;
    bed.Pass();
    CHECK((heard.Take("did not move for") == 0));
    bed.now += MsNs;
    bed.Pass();
    CHECK(heard.text.View().Contains("Reliable RPCs of 2 more objects to connection"));
    CHECK(heard.Take("did not move for") == 1);
    bed.now += 60'000 * MsNs;
    bed.Pass();
    CHECK(heard.text.IsEmpty());
    bed.Resolve(packet, false);
    bed.Drain();
}

// 아무것도 오지 않는 연결은 그 끝이 알린다. 다시 오면 그때부터 잰다.
TEST(NetRpcStalls_SilentConnectionsAreNotTold) {
    ReplicationTypes types;
    Heard heard(types);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.Server(object).SendTell(1);
    TestPacket packet;
    bed.Pass();
    bed.Write(packet);
    bed.Rpcs().SetSilent(bed.Connection(), true);
    bed.now += 20'000 * MsNs;
    bed.Pass();
    bed.Rpcs().SetSilent(bed.Connection(), false);
    bed.Pass();
    bed.now += 4'999 * MsNs;
    bed.Pass();
    CHECK(heard.Take(Stuck) == 0);
    bed.now += MsNs;
    bed.Pass();
    CHECK(heard.Take(Stuck) == 1);
    bed.Rpcs().SetSilent(77, true); // 없는 연결이다
    bed.Resolve(packet, true);
    CHECK(bed.Read(packet) == ErrorCode::None);
}

// 창 밖의 것, 상대에 없는 객체를 가리키는 것, 끝나는 객체의 것이다.
TEST(NetRpcStalls_ServerSaysWhy) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    for (int32 value = 0; value < 40; ++value) {
        bed.Server(object).SendTell(value);
    }

    TestPacket packet;
    bed.Pass();
    bed.Write(packet);
    const Text full = ServerText(bed, object.id);
    CHECK((full.Has("7 RpcEvents::Tell (sent") && !full.Has("8 RpcEvents::Tell")));
    CHECK(full.Has(", 32 more"));
    Text waiting;
    const Guid tell = bed.server.replication.Table()
                          .At(bed.server.replication.Table().Find(TypeIdOf<RpcEvents>()))
                          ->Rpcs()[0]
                          .function->id;
    CHECK(bed.Rpcs().DescribeWaiting(tell, {}, waiting.out));
    CHECK(waiting.Has(": 40, the first sent, not confirmed"));
    CHECK(bed.Read(packet) == ErrorCode::None);
    bed.Resolve(packet, true);
    bed.Drain();

    // 가리키는 객체가 아직 상대에 없다. 그 생성이 가는 중이다.
    const auto fresh = bed.Add({.sync = false});
    bed.Pass();
    TestPacket creation;
    bed.Write(creation);
    Show(bed, object, fresh.root.Handle());
    bed.Server(object).SendTell(50);
    bed.Pass();
    const Text behind = ServerText(bed, object.id);
    CHECK(behind.Has("RpcEvents::Show (waits until the other side has the objects in its "
                     "arguments), 41 RpcEvents::Tell (behind the one before)"));
    CHECK(bed.Read(creation) == ErrorCode::None);
    bed.Resolve(creation, true);
    bed.Drain();

    bed.Server(object).SendTell(60);
    bed.server.replication.Unregister(object.id);
    bed.Pass();
    TestPacket end;
    bed.Write(end);
    CHECK(
        ServerText(bed, object.id).Has("goes with the end of the object, which is not confirmed"));
    CHECK(bed.Read(end) == ErrorCode::None);
    bed.Resolve(end, true);
}

TEST(NetRpcStalls_ClientTellsWhatDoesNotMove) {
    ReplicationTypes types;
    Heard heard(types);
    RpcBed bed(types, {.started = false});
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    mine.SendStep(1);
    // 로딩 중에는 언제나 막혀 있다. 알리지 않지만 물으면 까닭은 답한다.
    const auto pass = [&](uint64 ms) noexcept {
        bed.now += ms * MsNs;
        bed.sender.BeginPass(bed.now, &bed.client.stats);
    };
    pass(0);
    pass(60'000);
    CHECK(heard.Take(Stuck) == 0);
    Text text;
    CHECK(bed.sender.DescribeStream(object.id, bed.now, text.out));
    CHECK(text.Has("0 RpcCommands::Step (waits until the server starts this player)"));

    bed.Start();
    pass(0);
    RpcPacket packet;
    bed.Write(packet);
    bed.sender.SetSilent(true);
    pass(60'000);
    CHECK(heard.Take(Stuck) == 0);
    bed.sender.SetSilent(false);
    pass(0);
    pass(4'999);
    CHECK(heard.Take(Stuck) == 0);
    pass(1);
    CHECK(heard.text.View().Contains("to the server have not moved for 5.0 s. The first is "
                                     "RpcCommands::Step: sent, not confirmed"));
    CHECK(heard.Take(Stuck) == 1);
    pass(60'000);
    CHECK(heard.Take(Stuck) == 0);
    CHECK(bed.Read(packet) == NetFrameOutcome::Accepted);
    bed.Resolve(packet, true);
    bed.Run();
}

// 받아서 돌리지 못하는 것이다. 빈도, 앞의 것, 먼저 온 것을 가린다.
TEST(NetRpcStalls_ReceivedCallsSayWhy) {
    ReplicationTypes types;
    Heard heard(types);
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    const auto text = [&]() noexcept {
        Text out;
        CHECK(bed.receiver.DescribeStream(object.id, {}, out.out));
        return out;
    };
    mine.SendStep(1);
    mine.SendStep(2);
    mine.SendWave(3);
    (void)bed.Carry();
    CHECK(text().Has("expects 2, 0 RpcCommands::Step (behind the one before)"));
    bed.receiver.SetSettings(NeverRuns());
    bed.Run();
    CHECK(text().Has("0 RpcCommands::Step (over its rate limit), 1 RpcCommands::Step (behind"));
    Text waiting;
    const NetSchemaTable& table = bed.server.replication.Table();
    const auto& type = table.At(table.Find(TypeIdOf<RpcCommands>()));
    CHECK(bed.receiver.DescribeWaiting(type->Rpcs()[0].function->id, {}, waiting.out));
    CHECK(waiting.Has(", connection 1: 2, the first over its rate limit"));
    bed.receiver.SetSettings({});
    bed.now += 1'000 * MsNs;
    bed.Run();
    CHECK((text().Has("expects 2, nothing") && bed.server.Get(object.root).log.Size() == 3));

    // 앞의 것을 잃었다.
    mine.SendStep(4);
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    RpcPacket lost;
    bed.Write(lost);
    mine.SendStep(5);
    RpcPacket second;
    bed.Write(second);
    CHECK(bed.Read(second) == NetFrameOutcome::Accepted);
    CHECK(text().Has("expects 2, 3 RpcCommands::Step (arrived before an earlier one)"));
    bed.Resolve(second, true);
    bed.Resolve(lost, false);
    bed.Exchange();
    CHECK(bed.server.Get(object.root).log.Size() == 5);
}

// 빈도가 채워지지 않아 5 s 동안 돌지 못한 것이다.
TEST(NetRpcStalls_ServerTellsWhatDoesNotRun) {
    ReplicationTypes types;
    Heard heard(types);
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    mine.SendStep(1);
    mine.SendStep(2);
    (void)bed.Carry();
    bed.receiver.SetSettings(NeverRuns());
    const auto run = [&](uint64 ms) noexcept {
        bed.now += ms * MsNs;
        bed.Run();
    };
    run(0);
    run(4'999);
    CHECK(heard.Take(Stuck) == 0);
    run(1);
    CHECK(heard.text.View().Contains("2 reliable RPCs of object"));
    CHECK(heard.text.View().Contains("from connection 1 have not moved for 5.0 s. The first is "
                                     "RpcCommands::Step: over its rate limit"));
    CHECK(heard.Take(Stuck) == 1);
    run(60'000);
    CHECK(heard.Take(Stuck) == 0);
    bed.receiver.SetSettings({});
    run(1'000);
    CHECK((bed.receiver.QueuedCount() == 0 && bed.server.Get(object.root).log.Size() == 2));
}

// 객체가 시작하기를 기다리는 것이다.
TEST(NetRpcStalls_ClientTellsWhatDoesNotStart) {
    ReplicationTypes types;
    Heard heard(types);
    RpcEventBed bed(types);
    bed.Client().host.playing = false;
    const auto object = bed.Add();
    bed.Server(object).SendTell(1);
    bed.Server(object).SendTell(2);
    (void)bed.Sync();
    const auto pass = [&](uint64 ms) noexcept {
        bed.now += ms * MsNs;
        (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
    };
    pass(0);
    pass(4'999);
    CHECK(heard.Take(Stuck) == 0);
    pass(1);
    CHECK(heard.text.View().Contains("2 reliable RPCs of object"));
    CHECK(heard.text.View().Contains("from the server have not moved for 5.0 s. The first is "
                                     "RpcEvents::Tell: waits until the object has started"));
    CHECK(heard.Take(Stuck) == 1);
    const Text text = ClientText(bed.Client(), object.id, bed.now);
    CHECK(text.Has("RPCs from the server: expects 2, 0 RpcEvents::Tell (waits until the object has "
                   "started), 1 RpcEvents::Tell (behind the one before); the first for 5.0 s"));
    pass(60'000);
    CHECK(heard.Take(Stuck) == 0);
    bed.Client().host.playing = true;
    bed.Started();
    CHECK(bed.Heard(object, 1, 2));
    CHECK(ClientText(bed.Client(), object.id, bed.now).Has("expects 2, nothing"));
}

// 끈 동안은 아무것도 쓰지 않는다. 켜면 부름과 실행이 같은 순번으로 이어진다.
TEST(NetRpcLog_FollowsACall) {
    ReplicationTypes types;
    Heard heard(types);
    RpcEventBed bed(types, {.clients = 2});
    const auto object = bed.Add();
    bed.Server(object).SendTell(1);
    (void)bed.Sync();
    CHECK(heard.Take("RPC ") == 0);

    NetRpcLog& sent = bed.server.replication.RpcLog();
    NetRpcLog& got = bed.Client(1).replication.RpcLog();
    sent.BeginPass(true, bed.now);
    got.BeginPass(true, bed.now);
    bed.Server(object).SendTell(42);
    bed.Server(object).SendFlash(43);
    StringBuilder<> expected(types.allocator);
    AppendObjectId(expected.Append("RPC called: RpcEvents::Tell, object "), object.id);
    expected.AppendFormat(", connections {} (number 1), {} (number 1), (value: 42)",
                          bed.Connection(0), bed.Connection(1));
    CHECK(heard.text.View().Contains(expected.View()));
    CHECK(heard.text.View().Contains("RPC called: RpcEvents::Flash"));
    CHECK(heard.text.View().Contains("(value: 43)"));
    (void)heard.Take({});

    // 받는 쪽 하나만 켰다.
    (void)bed.Sync();
    CHECK((heard.text.View().Contains("RPC runs: RpcEvents::Tell, object ") &&
           heard.text.View().Contains(", number 1, (value: 42)")));
    CHECK(heard.Take("RPC runs:") == 2);

    // 버린 것도 같은 순번이다.
    bed.Server(object).SendTell(44);
    (void)heard.Take({});
    bed.server.replication.RemoveConnection(bed.Connection(0));
    CHECK(heard.text.View().Contains("RPC not sent (disconnected): RpcEvents::Tell"));
    CHECK(heard.Take(", number 2") == 1);
    sent.BeginPass(false, bed.now);
    got.BeginPass(false, bed.now);
}

TEST(NetRpcLog_ClientsAndServersSayTheSameNumber) {
    ReplicationTypes types;
    Heard heard(types);
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    const auto other = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    bed.client.replication.RpcLog().BeginPass(true, bed.now);
    bed.server.replication.RpcLog().BeginPass(true, bed.now);
    mine.SendStep(1);
    CHECK(heard.text.View().Contains("RPC called: RpcCommands::Step"));
    CHECK(heard.Take(", number 0, (value: 1)") == 1);
    bed.Exchange();
    CHECK(heard.text.View().Contains("RPC runs: RpcCommands::Step"));
    CHECK(heard.Take(", number 0, (value: 1)") == 1);

    // 받고 나서 돌리지 못한 것은 인자까지 적는다. 참조는 번호로 보인다.
    const SoftObjectRef<> none(NetAllocator());
    mine.SendPoint(WeakObjectRef<Object>(bed.On<RpcCommands>(other.id)->Handle()), Name(), {},
                   none);
    (void)bed.Carry();
    (void)heard.Take({});
    bed.dying = object.root.Handle();
    bed.Run();
    CHECK(heard.text.View().Contains("RPC received and dropped (no_object): RpcCommands::Point"));
    StringBuilder<> reference(types.allocator);
    AppendObjectId(reference.Append("(other: "), other.id);
    CHECK(heard.Take(reference.View()) == 1);
    bed.dying = {};

    // 소유를 잃은 뒤의 것은 실리지 않는다.
    mine.SendStep(3);
    (void)heard.Take({});
    bed.Own(object.id, false);
    bed.Sync();
    bed.sender.BeginPass(bed.now, &bed.client.stats);
    CHECK(heard.Take("RPC not sent (not_owner): RpcCommands::Step") == 1);
}

// 등록을 기다리는 호출이다. 인자가 가리키는 객체도 아직 번호가 없다.
TEST(NetRpcLog_HeldCallsShowTheirArguments) {
    ReplicationTypes types;
    Heard heard(types);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.server.replication.RpcLog().BeginPass(true, bed.now);
    RpcEventBed::Object other{.root = bed.server.Make<RpcEvents>()};
    bed.Expect(other.root.Handle(), other.root.Handle());
    Show(bed, object, other.root.Handle());
    CHECK((bed.last.held && heard.text.View().Contains("RPC held: RpcEvents::Show")));
    CHECK(heard.Take("(other: not replicated yet") == 1);
    Text waiting;
    const NetSchemaTable& table = bed.server.replication.Table();
    for (const NetRpcSchema& rpc : table.At(table.Find(TypeIdOf<RpcEvents>()))->Rpcs()) {
        if (rpc.FullName() == "RpcEvents::Show") {
            CHECK(bed.Rpcs().DescribeWaiting(rpc.function->id, {}, waiting.out));
        }
    }

    CHECK(waiting.Has("1 held until"));
    bed.Forget(other.root.Handle());
    other.id = bed.Register(other.root.Handle(), {});
    bed.Drain();
    (void)bed.Sync();
    StringBuilder<> reference(types.allocator);
    AppendObjectId(reference.Append("(other: "), other.id);
    CHECK(heard.text.View().Contains("RPC called: RpcEvents::Show"));
    CHECK(heard.Take(reference.View()) == 1);
}

// 긴 인자는 자르고, 1 s에 200줄까지만 쓰고, 넘은 수를 적는다.
TEST(NetRpcLog_StaysShort) {
    ReplicationTypes types;
    Heard heard(types);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    NetRpcLog& log = bed.server.replication.RpcLog();
    log.BeginPass(true, bed.now);
    Array<uint8> bytes(types.allocator);
    REQUIRE(bytes.TryResize(900));
    bed.Server(object).SendLoad(bytes);
    CHECK((heard.text.ByteCount() < 600 && heard.text.View().Contains("... (900 entries))")));
    bed.Drain(0, NetMaxBodyBytes);
    (void)heard.Take({});

    log.BeginPass(true, bed.now + 1'000 * MsNs);
    for (uint32 line = 0; line < NetRpcLog::MaxLines + 7; ++line) {
        log.Write("runs:", {.rpc = "Door::Open"});
    }

    CHECK(heard.Take("RPC runs: Door::Open") == NetRpcLog::MaxLines);
    log.BeginPass(true, bed.now + 1'999 * MsNs);
    CHECK(heard.text.IsEmpty());
    log.BeginPass(true, bed.now + 2'000 * MsNs);
    CHECK(heard.Take("7 more RPC lines were not written") == 1);
    log.Write("runs:", {});
    CHECK(heard.Take("RPC runs: (unknown)") == 1);

    // 끄면 남은 수를 바로 쓴다.
    for (uint32 line = 0; line < NetRpcLog::MaxLines; ++line) {
        log.Write("runs:", {});
    }

    (void)heard.Take({});
    log.BeginPass(false, bed.now + 2'001 * MsNs);
    CHECK(heard.Take("1 more RPC lines were not written") == 1);
    log.Write("runs:", {});
    log.WriteDrop("not sent", NetRpcDrop::Rate, {});
    CHECK((heard.text.IsEmpty() && !log.IsOn()));
    {
        NetRpcLog ending;
        ending.BeginPass(true, 0);
        for (uint32 line = 0; line <= NetRpcLog::MaxLines; ++line) {
            ending.Write("runs:", {});
        }

        (void)heard.Take({});
    }

    CHECK(heard.Take("1 more RPC lines were not written") == 1);
}

} // namespace net_rpc_diagnostics_tests_file
} // namespace rocks::net::test
