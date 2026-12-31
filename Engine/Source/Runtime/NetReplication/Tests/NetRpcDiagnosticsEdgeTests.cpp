#include "NetRpcTextTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetRpcMeter.h>
#include <NetReplication/NetStateText.h>
#include <NetReplication/NetTypeNames.h>

// 진단이 드문 때에도 맞는지 본다(Docs/Design/GameNetworking 8.19절): 본문 안에서 묻기, 번호를 다시
// 쓰는 흐름, 가운데가 빈 순번, 상속한 RPC, 로그의 연결 번호.
namespace rocks::net::test {
namespace net_rpc_diagnostics_edge_tests_file {

using namespace reflection_fixture;
using namespace rpc_text;

constexpr uint64 MsNs = RpcEventBed::MsNs;

template <class T>
Guid RpcId(ReplicationTypes& types, StringView fullName) noexcept {
    for (const NetRpcSchema& rpc : types.table.At(types.table.Find(TypeIdOf<T>()))->Rpcs()) {
        if (rpc.FullName() == fullName) {
            return rpc.function->id;
        }
    }

    CHECK(false);
    return {};
}

// 멈추지 않고 ms만큼 돈다.
void Pass(RpcEventBed& bed, uint64 ms) noexcept {
    if (ms == 0) {
        bed.Pass();
    }

    bed.Elapse(ms * MsNs);
}

void Pass(RpcBed& bed, uint64 ms) noexcept {
    constexpr uint64 StepMs = 200;
    for (; ms > StepMs; ms -= StepMs) {
        bed.now += StepMs * MsNs;
        bed.sender.BeginPass(bed.now, &bed.client.stats);
    }

    bed.now += ms * MsNs;
    bed.sender.BeginPass(bed.now, &bed.client.stats);
}

// 이만큼 멈췄다가 한 번 돈다.
void Stall(RpcEventBed& bed, uint64 ms) noexcept {
    bed.now += ms * MsNs;
    bed.Pass();
}

void Stall(RpcBed& bed, uint64 ms) noexcept {
    bed.now += ms * MsNs;
    bed.sender.BeginPass(bed.now, &bed.client.stats);
}

// 멈추지 않고 ms만큼 돈다.
void Receive(RpcEventBed& bed, uint64 ms) noexcept {
    constexpr uint64 StepMs = 200;
    for (; ms > StepMs; ms -= StepMs) {
        bed.now += StepMs * MsNs;
        (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
    }

    bed.now += ms * MsNs;
    (void)bed.Client().replication.ApplyPending(bed.Client().context, bed.now);
}

// 본문이 도는 동안 물어본 것이다. 도는 것과 이미 돈 것은 대기열에 없다.
TEST(NetRpcStalls_BodiesCanAskOnTheServer) {
    struct Asker {
        static void Ask(RpcCommands&, int32 value, void* user) noexcept {
            Asker& self = *static_cast<Asker*>(user);
            if (value == 2) {
                CHECK(self.bed->receiver.DescribeStream(self.id, {}, self.stream.out));
                CHECK(self.bed->receiver.DescribeWaiting(self.step, {}, self.waiting.out));
            }
        }

        RpcBed* bed;
        NetObjectId id;
        Guid step;
        Text stream{};
        Text waiting{};
    };

    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    Asker asker{
        .bed = &bed, .id = object.id, .step = RpcId<RpcCommands>(types, "RpcCommands::Step")};
    bed.server.Get(object.root).hook = &Asker::Ask;
    bed.server.Get(object.root).hookUser = &asker;
    for (int32 value = 1; value <= 3; ++value) {
        mine.SendStep(value);
    }

    mine.SendWave(4);
    bed.Exchange();
    CHECK(bed.server.Get(object.root).log.Size() == 4);
    CHECK(asker.stream.Has("expects 3, 2 RpcCommands::Step ("));
    CHECK((!asker.stream.Has("0 RpcCommands::Step") && !asker.stream.Has("1 RpcCommands::Step")));
    CHECK(asker.waiting.Has(", connection 1: 1, the first "));
}

TEST(NetRpcStalls_BodiesCanAskOnTheClient) {
    struct Asker {
        static void Ask(RpcEvents&, int32 value, void* user) noexcept {
            Asker& self = *static_cast<Asker*>(user);
            if (value == 2) {
                const NetClientReplication& replication = self.bed->Client().replication;
                CHECK(
                    replication.DescribeObject(self.id, {.nowNs = self.bed->now}, self.stream.out));
                CHECK(replication.DescribeWaitingRpcs(self.tell, self.waiting.out));
            }
        }

        RpcEventBed* bed;
        NetObjectId id;
        Guid tell;
        Text stream{};
        Text waiting{};
    };

    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    Asker asker{.bed = &bed, .id = object.id, .tell = RpcId<RpcEvents>(types, "RpcEvents::Tell")};
    bed.On(object)->hook = &Asker::Ask;
    bed.On(object)->hookUser = &asker;
    for (int32 value = 1; value <= 3; ++value) {
        bed.Server(object).SendTell(value);
    }

    bed.Server(object).SendFlash(4);
    (void)bed.Sync();
    CHECK(bed.HeardCount(object) == 4);
    CHECK(asker.stream.Has("RPCs from the server: expects 3, 2 RpcEvents::Tell ("));
    CHECK((!asker.stream.Has("0 RpcEvents::Tell") && !asker.stream.Has("1 RpcEvents::Tell")));
    CHECK(asker.waiting.Has(": 1, the first "));
}

// 다 확정된 흐름에는 기다린 시간이 없다. 새 회차가 같은 순번을 써도 처음부터 잰다.
TEST(NetRpcStalls_NewEpochsStartOver) {
    for (const bool rests : {true, false}) {
        ReplicationTypes types;
        Heard heard(types);
        RpcEventBed bed(types);
        const auto object = bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly});
        const auto own = [&](bool owned) noexcept {
            CHECK(bed.server.replication.SetOwner(object.id, owned ? bed.Connection() : 0));
        };
        bed.Server(object).SendTell(1);
        TestPacket first;
        bed.Pass();
        bed.Write(first);
        if (rests) {
            Pass(bed, 3'000);
            CHECK(bed.Read(first) == ErrorCode::None);
            bed.Resolve(first, true);
            CHECK(ServerText(bed, object.id).Has("RPCs to it: next 1, nothing\n"));
            Pass(bed, 0);
            own(false);
            (void)bed.Sync(); // 없앤다
            CHECK(bed.On(object) == nullptr);
            Pass(bed, 60'000);
            own(true);
        } else {
            // 막힌 채로 나갔다가 단계가 지나기 전에 돌아온다.
            Pass(bed, 4'000);
            own(false);
            own(true);
        }

        bed.Server(object).SendTell(2);
        TestPacket second;
        bed.now += 1'000 * MsNs;
        bed.Pass();
        bed.Write(second);
        Pass(bed, 4'999);
        CHECK(heard.Take(Stuck) == 0);
        Pass(bed, 1);
        CHECK(heard.Take(Stuck) == 1);
        if (!rests) {
            bed.Resolve(first, false);
        }

        bed.Resolve(second, false);
        bed.Drain();
        CHECK(bed.Heard(object, 2, 1));
    }
}

// 보내지 못한 것을 버리면 그 순번을 다음 것이 다시 쓴다. 단계가 지나기 전에 불러도 처음부터 잰다.
TEST(NetRpcStalls_DroppedNumbersStartOver) {
    ReplicationTypes types;
    Heard heard(types);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    Array<uint8> large(types.allocator);
    CHECK(large.TryResize(1'500));
    bed.Server(object).SendLoad(large);
    Pass(bed, 0);
    Pass(bed, 4'000);
    CHECK(ServerText(bed, object.id).Has("; the first for 4.0 s"));
    TestMessages messages(types.allocator);
    messages.room.largest = 1'000; // 이제 보낼 수 없다
    bed.Rpcs().SendMessages(bed.Connection(), messages);
    CHECK(bed.SendDrops(NetRpcDrop::TooLarge) == 1);
    bed.Server(object).SendTell(2);
    CHECK(ServerText(bed, object.id).Has("RPCs to it: next 1, 0 RpcEvents::Tell ("));
    CHECK(!ServerText(bed, object.id).Has("the first for"));
    Stall(bed, 1'000);
    Pass(bed, 4'999);
    CHECK(heard.Take(Stuck) == 0);
    Pass(bed, 1);
    CHECK(heard.Take(Stuck) == 1);
    bed.Drain();
    CHECK(bed.Heard(object, 2, 1));
}

// 확정된 뒤 60 s 조용하던 흐름이다. 다음 것은 그때부터 잰다.
TEST(NetRpcStalls_QuietStreamsStartOver) {
    ReplicationTypes types;
    Heard heard(types);
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    const auto text = [&]() noexcept {
        Text out;
        CHECK(bed.sender.DescribeStream(object.id, bed.now, out.out));
        return out;
    };
    mine.SendStep(1);
    RpcPacket packet;
    Pass(bed, 0);
    bed.Write(packet);
    Pass(bed, 3'000);
    CHECK(text().Has("; the first for 3.0 s"));
    CHECK(bed.Read(packet) == NetFrameOutcome::Accepted);
    bed.Resolve(packet, true);
    CHECK(text().Has("next 1, nothing\n"));
    Pass(bed, 60'000);
    mine.SendStep(2);
    Pass(bed, 0);
    CHECK(!text().Has("the first for"));
    bed.Exchange();
    CHECK(heard.Take(Stuck) == 0);
}

// 앞의 것이 확정되어 맨 앞이 바뀌었다. 단계가 지나기 전에 물어도 앞의 것이 기다린 시간이 아니다.
TEST(NetRpcStalls_NextOnesStartOver) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    const auto text = [&]() noexcept {
        Text out;
        CHECK(bed.sender.DescribeStream(object.id, bed.now, out.out));
        return out;
    };
    mine.SendStep(1);
    RpcPacket packet;
    Pass(bed, 0);
    bed.Write(packet);
    mine.SendStep(2);
    Pass(bed, 3'000);
    CHECK(text().Has("; the first for 3.0 s"));
    CHECK(bed.Read(packet) == NetFrameOutcome::Accepted);
    bed.Resolve(packet, true);
    CHECK(text().Has("1 RpcCommands::Step ("));
    CHECK(!text().Has("the first for"));
    bed.Exchange();
}

// 클라이언트의 흐름은 객체 번호마다다. 막혀 있던 번호를 새 객체가 받자마자 부른다.
TEST(NetRpcStalls_ReusedNumbersStartOverOnTheClient) {
    ReplicationTypes types;
    Heard heard(types);
    RpcBed bed(types, {.server = {.maxObjects = 2}}); // 객체 하나의 자리다
    auto old = bed.Add<RpcCommands>();
    bed.On<RpcCommands>(old.id)->SendStep(1);
    RpcPacket lost;
    Pass(bed, 0);
    bed.Write(lost);
    Pass(bed, 4'000);
    bed.server.replication.Unregister(old.id);
    bed.Sync();
    bed.Sync();
    const auto fresh = bed.Add<RpcCommands>();
    REQUIRE(fresh.id.Index() == old.id.Index());
    bed.On<RpcCommands>(fresh.id)->SendStep(2);
    RpcPacket second;
    Stall(bed, 1'000);
    bed.Write(second);
    Pass(bed, 4'999);
    CHECK(heard.Take(Stuck) == 0);
    Pass(bed, 1);
    CHECK(heard.Take(Stuck) == 1);
    bed.Resolve(lost, false);
    bed.Resolve(second, false);
    bed.Exchange();
    CHECK(bed.server.Get(fresh.root).log.Size() == 1);
}

// 클라이언트가 World를 시작하기 전에는 무엇도 돌지 않는다. 막힌 것이 아니다.
TEST(NetRpcStalls_LoadingClientsAreNotTold) {
    ReplicationTypes types;
    Heard heard(types);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    bed.Client().host.started = false;
    bed.Client().host.playing = false;
    bed.Server(object).SendTell(1);
    (void)bed.Sync();
    Receive(bed, 0);
    Receive(bed, 20'000);
    Receive(bed, 20'000);
    CHECK(heard.Take(Stuck) == 0);
    CHECK(ClientText(bed.Client(), object.id, bed.now).Has("expects 1, 0 RpcEvents::Tell ("));
    bed.Client().host.started = true;
    Receive(bed, 0);
    Receive(bed, 4'999);
    CHECK(heard.Take(Stuck) == 0);
    Receive(bed, 1);
    CHECK(heard.Take("have not moved for 5.0 s. The first is RpcEvents::Tell") == 1);

    // 다시 로딩하면 잰 것을 버린다.
    bed.Client().host.started = false;
    Receive(bed, 1);
    bed.Client().host.started = true;
    Receive(bed, 0);
    Receive(bed, 4'999);
    CHECK(heard.Take(Stuck) == 0);
    bed.Client().host.playing = true;
    bed.Started();
    CHECK(bed.Heard(object, 1, 1));
}

// 가운데 것이 버려져 순번만 왔다. 남은 것은 자기 순번으로 보인다.
TEST(NetRpcStalls_NumbersAreTheOnesThatArrived) {
    ReplicationTypes types;
    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    mine.SendStep(1);
    (void)bed.Carry();
    mine.SendStep(2);
    RpcPacket lost;
    Pass(bed, 0);
    bed.Write(lost);
    bed.Resolve(lost, false);
    bed.Own(object.id, false);
    bed.Sync();
    Pass(bed, 0);
    bed.Own(object.id, true);
    bed.Sync();
    mine.SendStep(3);
    (void)bed.Carry();
    Text text;
    CHECK(bed.receiver.DescribeStream(object.id, {}, text.out));
    CHECK(text.Has("expects 3, 0 RpcCommands::Step ("));
    CHECK((text.Has("), 2 RpcCommands::Step (") && !text.Has("1 RpcCommands::Step")));
    bed.Run();
    CHECK((bed.server.Get(object.root).log.Size() == 2 && bed.Got(StatRpcEmpty) == 1));
}

TEST(NetRpcStalls_NumbersAreTheOnesThatArrivedOnTheClient) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly, .keep = true});
    const auto own = [&](bool owned) noexcept {
        CHECK(bed.server.replication.SetOwner(object.id, owned ? bed.Connection() : 0));
    };
    bed.Client().host.playing = false;
    bed.Server(object).SendTell(1);
    (void)bed.Sync();
    bed.Server(object).SendTell(2);
    TestPacket lost;
    bed.Pass();
    bed.Write(lost);
    own(false);
    bed.Resolve(lost, false);
    bed.Drain();
    own(true);
    bed.Server(object).SendTell(3);
    bed.Drain();
    const Text text = ClientText(bed.Client(), object.id, bed.now);
    CHECK(text.Has("expects 3, 0 RpcEvents::Tell ("));
    CHECK(text.Has("), 2 RpcEvents::Tell (behind the one before)"));
    bed.Client().host.playing = true;
    bed.Started();
    CHECK(bed.HeardCount(object) == 2);
}

// 비신뢰의 빈도는 받을 때 쓴다. 다른 한도에 걸린 것은 이 RPC의 비율이 아니다.
TEST(NetRpcMeter_RatesAreOfEachRpcOnly) {
    ReplicationTypes types;
    {
        RpcBed bed(types, {.settings = {.defaultRate = 4.0, .defaultBurst = 4}});
        const auto object = bed.Add<RpcModelChild>();
        bed.On<RpcModelChild>(object.id)->SendBoost();
        bed.Exchange();
        const NetRpcMeter& got = bed.server.replication.RpcMeter();
        CHECK(RpcText(got, "RpcModelChild::Boost").Has("at most 25%"));
    }

    {
        // 남은 것이 하나에 조금 못 미친다. 하나를 더 쓸 수 없으므로 가득이다.
        RpcBed bed(types);
        const auto object = bed.Add<RpcModel>();
        RpcModel& mine = *bed.On<RpcModel>(object.id);
        const NetRpcMeter& sent = bed.client.replication.RpcMeter();
        for (uint32 count = 0; count < 3; ++count) {
            mine.SendRequestAim(Vec3{1.0F, 0.0F, 0.0F}, 7);
        }

        CHECK(RpcText(sent, "RpcModel::RequestAim").Has("at most 75%"));
        bed.now += 50 * MsNs;
        mine.SendRequestAim(Vec3{1.0F, 0.0F, 0.0F}, 7);
        CHECK(RpcText(sent, "RpcModel::RequestAim").Has("at most 100%"));
        bed.Exchange();
    }

    RpcBed bed(types, {.settings = {.maxPerSecond = 1.0}});
    const auto object = bed.Add<RpcCommands>();
    for (int32 value = 0; value < 3; ++value) {
        bed.On<RpcCommands>(object.id)->SendStep(value);
    }

    CHECK(bed.last.drop == NetRpcDrop::Rate);
    const NetRpcMeter& sent = bed.client.replication.RpcMeter();
    CHECK(RpcText(sent, "RpcCommands::Step").Has("at most 0%"));
    bed.Exchange();
}

// 상속한 RPC의 이름은 선언한 클래스의 것이다. 로그에서 본 이름을 net.rpcs에 넣을 수 있다.
TEST(NetRpcLog_InheritedRpcsKeepTheirName) {
    ReplicationTypes types;
    Heard heard(types);
    RpcBed bed(types);
    const auto object = bed.Add<RpcModelChild>();
    bed.client.replication.RpcLog().BeginPass(true, bed.now);
    bed.On<RpcModelChild>(object.id)->SendRequestAim(Vec3{1.0F, 0.0F, 0.0F}, 7);
    CHECK(heard.Take("RPC called: RpcModel::RequestAim, object ") == 1);
    bed.On<RpcModelChild>(object.id)->SendBoost();
    CHECK(heard.Take("RPC called: RpcModelChild::Boost, object ") == 1);
    const NetRpcMeter& sent = bed.client.replication.RpcMeter();
    CHECK(RpcText(sent, "RpcModel::RequestAim").Has("to connections: 1"));
    bed.Exchange();
    const NetRpcMeter& got = bed.server.replication.RpcMeter();
    CHECK(RpcText(got, "RpcModel::RequestAim").Has("received 1, ran 1"));
    CHECK(RpcText(got, "RpcModelChild::Boost").Has("received 1, ran 1"));
    CHECK(bed.server.Get(object.root).calls == 2);

    // 표에 없는 타입의 이름도 같은 규칙이다.
    const auto type = types.types.Acquire(TypeIdOf<RpcModelChild>());
    REQUIRE(type);
    for (uint32 number = 0; number < 4; ++number) {
        StringBuilder<> name(types.allocator);
        AppendNetRpcName(name, type.Value(), number);
        CHECK(
            name.View() ==
            types.table.At(types.table.Find(TypeIdOf<RpcModelChild>()))->Rpcs()[number].FullName());
    }
}

// 복제의 연결 번호는 다시 쓴다. 로그에는 정해 준 번호가 남는다.
TEST(NetRpcLog_ShowsTheNumberOfTheSession) {
    ReplicationTypes types;
    Heard heard(types);
    {
        RpcEventBed bed(types);
        NetServerReplication& replication = bed.server.replication;
        CHECK(replication.LogNumberOf(bed.Connection()) == bed.Connection());
        replication.SetLogNumber(bed.Connection(), 71);
        replication.SetLogNumber(bed.Connection() + 1, 72); // 없는 연결이다
        CHECK(replication.LogNumberOf(bed.Connection()) == 71);
        CHECK(replication.LogNumberOf(bed.Connection() + 1) == bed.Connection() + 1);
        const auto object = bed.Add();
        replication.RpcLog().BeginPass(true, bed.now);
        bed.Server(object).SendTell(1);
        CHECK(heard.Take(", connections 71 (number 0), ") == 1);
        TestPacket packet;
        Pass(bed, 0);
        bed.Write(packet);
        Pass(bed, 5'000);
        CHECK(heard.Take("to connection 71 have not moved") == 1);
        replication.RemoveConnection(bed.Connection());
        CHECK(heard.text.View().Contains("RPC not sent (disconnected): RpcEvents::Tell"));
        CHECK(heard.Take(", connection 71") == 1);
        CHECK(replication.LogNumberOf(bed.Connection()) == bed.Connection());
    }

    RpcBed bed(types);
    const auto object = bed.Add<RpcCommands>();
    bed.server.replication.SetLogNumber(bed.connection, 71);
    bed.server.replication.RpcLog().BeginPass(true, bed.now);
    RpcCommands& mine = *bed.On<RpcCommands>(object.id);
    mine.SendStep(1);
    bed.Exchange();
    CHECK(heard.text.View().Contains("RPC runs: RpcCommands::Step"));
    CHECK(heard.Take(", connection 71") == 1);
    mine.SendStep(2);
    (void)bed.Carry();
    bed.receiver.SetSettings(NeverRuns());
    bed.Run();
    bed.Elapse(5'000 * MsNs);
    CHECK(heard.Take("from connection 71 have not moved") == 1);
    bed.receiver.SetSettings({});
    bed.now += 1'000 * MsNs;
    bed.dying = object.root.Handle();
    bed.Run();
    CHECK(heard.text.View().Contains("RPC received and dropped (no_object): RpcCommands::Step"));
    CHECK(heard.Take(", connection 71") == 1);
}

// 검증 함수가 대상을 없애면 돌지 않는다. 돈다는 줄도 남지 않는다.
TEST(NetRpcLog_CallsThatValidationEndsDoNotRun) {
    ReplicationTypes types;
    Heard heard(types);
    RpcBed bed(types);
    const auto object = bed.Add<RpcModel>();
    bed.server.replication.RpcLog().BeginPass(true, bed.now);
    struct Ending {
        RpcBed* bed;
        ObjectHandle object;
    } ending{.bed = &bed, .object = object.root.Handle()};
    RpcModel& target = bed.server.Get(object.root);
    target.hookUser = &ending;
    target.checkHook = [](void* user) noexcept {
        Ending& self = *static_cast<Ending*>(user);
        self.bed->dying = self.object;
    };
    bed.On<RpcModel>(object.id)->SendRequestAim(Vec3{1.0F, 0.0F, 0.0F}, 7);
    bed.Exchange();
    CHECK((target.calls == 0 && bed.refusals == 0));
    CHECK(bed.ReceiveDrops(NetRpcDrop::NoObject) == 1);
    CHECK(heard.text.View().Contains("RPC received and dropped (no_object): RpcModel::RequestAim"));
    CHECK(heard.Take("RPC runs:") == 0);
}

} // namespace net_rpc_diagnostics_edge_tests_file
} // namespace rocks::net::test
