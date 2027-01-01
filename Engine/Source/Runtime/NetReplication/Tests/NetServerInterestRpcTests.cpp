#include "NetServerInterestTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/NFailAllocator.h>

// 받을 연결이 판정에서 정해지는 객체의 RPC다(Docs/Design/GameNetworking 7.13·8.11·8.15절). 부른
// 때에는 어느 연결이 받을지, 인자가 가리키는 객체가 그 연결에 있을지 아직 모른다.
namespace rocks::net::test {
namespace net_server_interest_rpc_tests_file {

using namespace reflection_fixture;
using namespace server_interest;
using rocks::test::NFailAllocator;
using Object = InterestBed::Object;

constexpr uint64 PatienceMs = NetRpcOutbox::MaxArgumentWaitMs;

void Show(InterestBed& scene, const Object& from, const Object& other) noexcept {
    scene.bed.Server(from).SendShow(WeakObjectRef<rocks::Object>(other.root.Handle()), Name(), {},
                                    SoftObjectRef<>(NetAllocator()));
    CHECK(scene.bed.last.drop == NetRpcDrop::None);
}

// 이 클라이언트의 from이 마지막으로 받은 인자가 이쪽의 other인지다.
bool Shown(InterestBed& scene, const Object& from, const Object& other, uint32 at = 0) noexcept {
    const RpcEvents* mine = scene.bed.On(from, at);
    const RpcEvents* theirs = scene.bed.On(other, at);
    return mine != nullptr && theirs != nullptr && mine->target == theirs->Handle();
}

// 이번 패스의 판정이 인자의 객체를 들인다. 부른 때에 없다고 null로 보내지 않는다.
TEST(NetServerInterestRpc_ArgumentsArrivingThisPassAreKnown) {
    ReplicationTypes types;
    InterestBed scene(types);
    const auto speaker = scene.bed.Add();
    const auto other = scene.Spawn(Away / 2.0);
    scene.Sync(2);
    CHECK((!scene.Has(other.id, 0) && !scene.Has(other.id, 1)));
    Show(scene, speaker, other);
    scene.bed.Server(speaker).SendTell(1);
    scene.View(0, Away / 2.0);
    scene.bed.Pass();
    for (const uint32 at : {0u, 1u}) {
        // 먼 쪽은 기다리지 않는다. 가까운 쪽은 만들기가 확정될 때까지 뒤의 것도 기다린다.
        TestPacket packet;
        scene.bed.Write(packet, at);
        CHECK(scene.bed.Read(packet, at) == ErrorCode::None);
        CHECK(scene.bed.HeardCount(speaker, at) == (at == 0 ? 0u : 2u));
        scene.bed.Resolve(packet, true, at);
    }

    scene.Sync(2);
    CHECK((scene.bed.HeardCount(speaker) == 2 && Shown(scene, speaker, other)));
    CHECK(scene.bed.On(speaker, 1)->target.IsNull());
    CHECK((scene.bed.Got(StatRpcUnresolvedArg, 0) == 0));
}

// 파괴를 보내는 중이던 객체가 돌아온다.
TEST(NetServerInterestRpc_ReturningArgumentsAreKnown) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    scene.Interest().SetSettings({.leaveDelayMs = 0});
    const auto speaker = scene.bed.Add();
    const auto other = scene.Spawn(0.0);
    scene.Sync(2);
    scene.Place(other.id, Away);
    scene.bed.Pass();
    TestPacket destroy;
    scene.bed.Write(destroy);
    REQUIRE(scene.State(other.id) == NetRecordState::Destroying);
    CHECK(scene.bed.Read(destroy) == ErrorCode::None);
    Show(scene, speaker, other);
    scene.Place(other.id, 0.0);
    scene.bed.Pass();
    TestPacket packet;
    scene.bed.Write(packet);
    CHECK((scene.bed.Read(packet) == ErrorCode::None && scene.bed.HeardCount(speaker) == 0));
    scene.bed.Resolve(destroy, true);
    scene.bed.Resolve(packet, true);
    scene.Sync(2);
    CHECK((scene.bed.HeardCount(speaker) == 1 && Shown(scene, speaker, other)));
}

// 만들기가 확정되기 전에 멈춘 객체다. 돌아오면 만들기를 잃어도 인자가 null이 되지 않고, 돌아오지
// 않으면 기다리지 않는다.
TEST(NetServerInterestRpc_PausedArgumentsWaitOnlyWhenTheyReturn) {
    ReplicationTypes types;
    for (const bool returns : {true, false}) {
        InterestBed scene(types, 1);
        scene.Interest().SetSettings({.leaveDelayMs = 0});
        const auto speaker = scene.bed.Add();
        const auto other = scene.Spawn(0.0, {.keep = true});
        scene.bed.Pass();
        TestPacket creation;
        scene.bed.Write(creation);
        CHECK(creation.bytes != 0);
        scene.Place(other.id, Away);
        scene.bed.Pass();
        REQUIRE(scene.State(other.id) == NetRecordState::Paused);
        CHECK(!scene.Interest().IsNear(scene.bed.Connection(), other.id.Index()));
        Show(scene, speaker, other);
        if (returns) {
            scene.Place(other.id, 0.0);
        }

        scene.bed.Pass();
        TestPacket packet;
        scene.bed.Write(packet);
        CHECK(scene.bed.Read(packet) == ErrorCode::None);
        CHECK(scene.bed.HeardCount(speaker) == (returns ? 0u : 1u));
        scene.bed.Resolve(creation, false);
        scene.bed.Resolve(packet, true);
        scene.Sync(3);
        CHECK(scene.bed.HeardCount(speaker) == 1);
        CHECK(Shown(scene, speaker, other) == returns);
    }
}

// 먼저 부르고 같은 프레임에 인자를 보인다. 필터·그룹·소유자 무엇으로 보여도 같다.
TEST(NetServerInterestRpc_ArgumentsShownAfterTheCallAreKnown) {
    ReplicationTypes types;
    for (const uint32 way : {0u, 1u, 2u, 3u}) {
        InterestBed scene(types, 1);
        const uint32 connection = scene.bed.Connection();
        auto group = scene.Server().AddGroup("Hidden");
        REQUIRE(group);
        const auto speaker = scene.bed.Add();
        const auto other = scene.bed.Add(
            {.filter = way == 3 ? NetObjectFilter::Always : NetObjectFilter::OwnerOnly,
             .sync = false});
        if (way == 3) {
            REQUIRE(scene.Server().SetObjectGroup(other.id, group.Value()));
        }

        scene.Sync(2);
        REQUIRE(!scene.Has(other.id));
        Show(scene, speaker, other);
        if (way == 0) {
            scene.SetFilter(other.id, NetObjectFilter::Spatial);
            scene.Place(other.id, 0.0);
        } else if (way == 1) {
            scene.SetFilter(other.id, NetObjectFilter::Always);
        } else if (way == 2) {
            REQUIRE(scene.Server().SetOwner(other.id, connection));
        } else {
            REQUIRE(scene.Server().SetGroupMember(group.Value(), connection, true));
        }

        scene.bed.Pass();
        REQUIRE(scene.State(other.id) == NetRecordState::Creating);
        TestPacket packet;
        scene.bed.Write(packet);
        CHECK((scene.bed.Read(packet) == ErrorCode::None && scene.bed.HeardCount(speaker) == 0));
        scene.bed.Resolve(packet, true);
        scene.Sync(2);
        CHECK((scene.bed.HeardCount(speaker) == 1 && Shown(scene, speaker, other)));
    }
}

// 먼 객체를 넘기는 호출이 한 프레임에 많다. 판정이 바로 답하므로 기다린다고 경고하지 않는다.
TEST(NetServerInterestRpc_FarArgumentsDoNotWarn) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    InterestBed scene(types, 1);
    const auto speaker = scene.bed.Add();
    const auto other = scene.Spawn(Away);
    scene.Sync(2);
    constexpr usize Count = NetRpcOutbox::MaxStreamCalls / 2;
    for (usize call = 0; call < Count; ++call) {
        Show(scene, speaker, other);
    }

    scene.bed.Drain();
    CHECK((scene.bed.HeardCount(speaker) == Count && scene.bed.On(speaker)->target.IsNull()));
    CHECK((logs.warnings == 0 && logs.errors == 0));
}

// 번호가 가는 중인 레벨 객체다. 이번 판정으로 가까워지면 기다리고, 멀면 기다리지 않는다.
TEST(NetServerInterestRpc_BindingArgumentsAreKnown) {
    ReplicationTypes types;
    for (const bool isNear : {true, false}) {
        SpatialLevel scene(types);
        NetServerReplication& server = scene.rig.server.replication;
        server.Rpcs().Configure({}, &scene.rig.server.stats);
        RootRef<RpcEvents> speaker = scene.rig.server.Make<RpcEvents>();
        auto id = server.Register({.root = speaker.Handle()}, scene.rig.server.context);
        REQUIRE(id);
        CHECK(scene.rig.plain.TryPushBack(id.Value()));
        (void)scene.rig.Load(1);
        scene.rig.Report();
        while (scene.rig.HearReport()) {
        }

        scene.rig.Speak();
        REQUIRE(scene.rig.RecordOf(scene.ids[3]) == NetRecordState::Binding);
        CHECK(!server.Interest().IsNear(scene.rig.connection, scene.ids[3].Index()));
        const auto type =
            scene.rig.server.registry.AcquireType(scene.rig.server.access, speaker.Handle());
        REQUIRE(type);
        const NetObjectPart* part = server.PartOf(server.FindReference(speaker.Handle()));
        REQUIRE(part != nullptr);
        const Span<const NetRpcSchema> rpcs = server.Table().At(part->schema)->Rpcs();
        uint32 number = 0;
        while (rpcs[number].FullName() != StringView("RpcEvents::Show")) {
            ++number;
        }

        const WeakObjectRef<rocks::Object> other(server.Parts(scene.ids[3])[0].object);
        const Name label;
        const ClassRef<ReplicatedModel> kind;
        const SoftObjectRef<> icon(types.allocator);
        const void* const arguments[] = {&other, &label, &kind, &icon};
        CHECK(server.Rpcs().Submit(speaker.Handle(), number, arguments, 0).drop ==
              NetRpcDrop::None);
        if (isNear) {
            scene.Place(3, 0.0);
        }

        // 번호가 닿는 패스에도 판정한 뒤, 보내기 앞에 다시 본다(NetServerHost::Replicate).
        scene.rig.Speak();
        server.Rpcs().BeginPass(0);
        CHECK(scene.rig.RecordOf(scene.ids[3]) == NetRecordState::Binding);
        (void)scene.rig.PassPackets();
        REQUIRE(scene.rig.client.Get<RpcEvents>(id.Value()) != nullptr);
        CHECK(scene.rig.client.Get<RpcEvents>(id.Value())->log.IsEmpty() == isNear);
        while (scene.rig.HearMessage()) {
        }

        scene.rig.Speak();
        server.Rpcs().BeginPass(0);
        (void)scene.rig.PassPackets();
        const RpcEvents* mine = scene.rig.client.Get<RpcEvents>(id.Value());
        REQUIRE(mine != nullptr);
        CHECK(mine->log.Size() == 1);
        if (isNear) {
            CHECK((!mine->target.IsNull() && mine->target == scene.rig.Placed(1, 3)));
        }
    }
}

// 묶음을 끝내 구하지 못하는 인자다. 정한 시간이 지나면 null로 가고, 끝내는 객체도 놓인다.
TEST(NetServerInterestRpc_UnjudgedArgumentsEndTheWait) {
    constexpr uint64 StepMs = 250; // 멈춘 시간은 이만큼만 센다
    ReplicationTypes types;
    for (const uint64 stallMs : {StepMs, uint64{30'000}}) {
        InterestBed scene(types, 1);
        const auto speaker = scene.bed.Add();
        const auto lost = scene.bed.Add({.filter = NetObjectFilter::Spatial, .sync = false});
        scene.Sync();
        Show(scene, speaker, lost);
        scene.bed.Server(speaker).SendTell(1);
        scene.Server().StopReplication(speaker.id, scene.bed.server.context);
        scene.Sync(4);
        CHECK((scene.bed.HeardCount(speaker) == 0 && scene.bed.Client().host.detached == 0));
        scene.bed.now += stallMs * RpcEventBed::MsNs;
        scene.Sync();
        scene.bed.Elapse((PatienceMs - StepMs - 1) * RpcEventBed::MsNs);
        CHECK(scene.bed.Rpcs().PendingCalls(scene.bed.Connection()) == 2);
        TestPacket none;
        scene.bed.Write(none);
        CHECK(none.bytes == 0);
        scene.bed.now += RpcEventBed::MsNs;
        scene.Sync(3);
        CHECK(scene.bed.Client().host.detached == 1);
        CHECK(!scene.Server().IsRegistered(speaker.id));
        CHECK(scene.bed.Rpcs().PendingCalls(scene.bed.Connection()) == 0);
        CHECK(scene.bed.Got(StatRpcUnresolvedArg) == 1);
    }
}

// 판정받지 못했어도 소유자에게는 이미 있다. 그 연결의 것은 기다리지 않는다.
TEST(NetServerInterestRpc_OwnedArgumentsNeedNoJudgement) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    const auto speaker = scene.bed.Add();
    const auto lost =
        scene.bed.Add({.owner = 0, .filter = NetObjectFilter::Spatial, .sync = false});
    scene.Sync(3);
    REQUIRE(scene.State(lost.id) == NetRecordState::Present);
    Show(scene, speaker, lost);
    scene.Sync();
    CHECK((scene.bed.HeardCount(speaker) == 1 && Shown(scene, speaker, lost)));
}

// 감춰 두던 객체를 보이는 프레임에 부른다. 판정이 들이는 연결도 받는다.
TEST(NetServerInterestRpc_ShownObjectsSpeakToTheNear) {
    ReplicationTypes types;
    for (const int32 owner : {-1, 1}) {
        InterestBed scene(types);
        const auto object =
            scene.bed.Add({.owner = owner, .filter = NetObjectFilter::OwnerOnly, .sync = false});
        scene.Sync(2);
        CHECK((!scene.Has(object.id, 0) && scene.Has(object.id, 1) == (owner == 1)));
        scene.SetFilter(object.id, NetObjectFilter::Spatial);
        scene.Place(object.id, 0.0);
        CHECK(!scene.Has(object.id, 0)); // 소유자가 아니면 물려받지 않는다
        scene.bed.Server(object).SendTell(1);
        scene.bed.Server(object).SendTell(2);
        CHECK(scene.bed.last.held);
        scene.Sync(2);
        CHECK((scene.bed.Heard(object, 1, 2, 0) && scene.bed.Rpcs().HeldCalls() == 0));
        CHECK(scene.bed.HeardCount(object, 1) == (owner == 1 ? 2u : 0u));
        CHECK(scene.Has(object.id, 1) == (owner == 1));
        // 판정한 뒤에는 바로 간다.
        scene.bed.Server(object).SendTell(3);
        CHECK(!scene.bed.last.held);
    }
}

// 먼 연결에 있던 것을 Spatial로 바꾸고 곧 끝낸다. 판정하지 않으므로 받던 연결이 마지막 말을 받는다.
TEST(NetServerInterestRpc_LastWordsDoNotWaitForTheJudgement) {
    ReplicationTypes types;
    LogCounter logs(types.allocator); // 정상이라 알리지 않는다
    for (const bool isStopped : {false, true}) {
        InterestBed scene(types);
        const auto object = scene.bed.Add();
        scene.SetFilter(object.id, NetObjectFilter::Spatial);
        scene.bed.Server(object).SendTell(1);
        CHECK(scene.bed.last.held);
        if (isStopped) {
            scene.Server().StopReplication(object.id, scene.bed.server.context);
        } else {
            scene.Server().Unregister(object.id);
        }

        CHECK((scene.bed.lastHeld.drop == NetRpcDrop::None && scene.bed.Rpcs().HeldCalls() == 0));
        for (const uint32 at : {0u, 1u}) {
            CHECK(scene.bed.Rpcs().PendingCalls(scene.bed.Connection(at)) == 1);
        }

        scene.Sync(3);
        CHECK((scene.bed.CallDrops(NetRpcDrop::NotRegistered) == 0 && logs.warnings == 0));
        for (const uint32 at : {0u, 1u}) {
            CHECK(scene.bed.Rpcs().PendingCalls(scene.bed.Connection(at)) == 0);
            CHECK(scene.bed.Got(StatRpcExecuted, at) == 1);
        }
    }
}

// 묶음을 구하지 못하는 객체의 RPC다. 받던 소유자에게는 정한 시간 뒤에, 끝날 때는 바로 간다.
TEST(NetServerInterestRpc_UnjudgedObjectsSpeakToTheirReceivers) {
    ReplicationTypes types;
    LogCounter logs(types.allocator); // 소유자에게만 가는 것이라 판정 전에 가도 정상이다
    for (const bool isEnded : {false, true}) {
        InterestBed scene(types, 1);
        const auto object =
            scene.bed.Add({.owner = 0, .filter = NetObjectFilter::Spatial, .sync = false});
        scene.Sync(3);
        REQUIRE(scene.State(object.id) == NetRecordState::Present);
        scene.bed.Server(object).SendAnswer(1);
        CHECK(scene.bed.last.held);
        scene.Sync(3);
        CHECK((scene.bed.HeardCount(object) == 0 && scene.bed.Rpcs().HeldCalls() == 1));
        if (isEnded) {
            scene.Server().Unregister(object.id);
        } else {
            scene.bed.Elapse(PatienceMs * RpcEventBed::MsNs);
        }

        scene.Sync(2);
        CHECK((scene.bed.Rpcs().HeldCalls() == 0 && scene.bed.Got(StatRpcExecuted) == 1));
        CHECK((scene.bed.lastHeld.drop == NetRpcDrop::None && logs.warnings == 0));
    }
}

// 판정을 기다리는 동안 많이 불러도 등록 전의 상한으로 버리지 않는다. 흐름이 넘치기 전에 푼다.
TEST(NetServerInterestRpc_ManyCallsBeforeTheJudgementArrive) {
    ReplicationTypes types;
    constexpr int32 Count = NetRpcOutbox::MaxStreamCalls / 2 + 20;
    LogCounter logs(types.allocator);
    InterestBed scene(types);
    const auto object = scene.bed.Add();
    scene.SetFilter(object.id, NetObjectFilter::Spatial);
    scene.Place(object.id, 0.0);
    for (int32 value = 1; value <= Count; ++value) {
        scene.bed.Server(object).SendTell(value);
        CHECK(scene.bed.last.drop == NetRpcDrop::None);
    }

    // 판정이 들일 연결은 먼저 푼 것을 받지 못하므로 알린다.
    CHECK((scene.bed.Rpcs().HeldCalls() == 20 && logs.warnings == 1));
    for (const uint32 at : {0u, 1u}) {
        CHECK(scene.bed.Rpcs().FailureOf(scene.bed.Connection(at)) == NetRpcOutboxFailure::None);
    }

    scene.Sync(12);
    CHECK((scene.bed.Heard(object, 1, Count, 0) && !scene.Has(object.id, 1)));
}

// 아직 아무도 받지 않는 객체의 것을 일찍 풀면 갈 곳이 없다. 조용히 잃지 않는다.
TEST(NetServerInterestRpc_CallsWithoutReceiversAreTold) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    InterestBed scene(types, 1);
    const auto object = scene.bed.Add({.filter = NetObjectFilter::OwnerOnly, .sync = false});
    scene.Sync(2);
    scene.SetFilter(object.id, NetObjectFilter::Spatial);
    scene.Place(object.id, 0.0);
    constexpr int32 Half = NetRpcOutbox::MaxStreamCalls / 2;
    for (int32 value = 1; value < Half; ++value) {
        scene.bed.Server(object).SendTell(value);
    }

    CHECK((scene.bed.Rpcs().HeldCalls() == Half - 1 && logs.warnings == 0));
    scene.bed.Server(object).SendTell(Half);
    CHECK((scene.bed.Rpcs().HeldCalls() == 0 && logs.warnings == 1));
    CHECK(scene.bed.CallDrops(NetRpcDrop::NoRecipient) == Half);
    scene.bed.Server(object).SendTell(Half + 1);
    scene.Sync(2);
    CHECK((scene.bed.Heard(object, Half + 1, 1) && logs.warnings == 1));

    // 묶음을 구하지 못해 시간으로 풀리는 것도 알린다. 1초 안의 것은 뒤에 수로 알린다.
    const auto lost = scene.bed.Add({.filter = NetObjectFilter::Spatial, .sync = false});
    scene.Sync();
    for (uint32 call = 0; call < 3; ++call) {
        scene.bed.Server(lost).SendTell(1);
        scene.bed.Elapse(100 * RpcEventBed::MsNs);
    }

    const auto wait = [&](uint64 ms, usize held, uint32 warnings) noexcept {
        scene.bed.Elapse(ms * RpcEventBed::MsNs);
        CHECK((scene.bed.Rpcs().HeldCalls() == held && logs.warnings == warnings));
    };
    wait(PatienceMs - 301, 3, 1);
    wait(1, 2, 2);
    wait(100, 1, 2);
    wait(100, 0, 2);
    wait(799, 0, 2);
    wait(1, 0, 3);
    wait(PatienceMs, 0, 3);

    // 비신뢰 RPC는 잃을 수 있다. 처음 맞는 패스가 늦어 판정 전에 가도 세지 않는다.
    scene.bed.Server(lost).SendFlash(-7);
    wait(PatienceMs, 0, 3);
}

// 비신뢰 RPC가 줄을 채워 신뢰 RPC를 판정 전에 풀게 하지 않는다.
TEST(NetServerInterestRpc_UnreliableCallsDoNotEndTheWait) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    InterestBed scene(types, 1);
    const auto object = scene.bed.Add({.filter = NetObjectFilter::OwnerOnly, .sync = false});
    scene.Sync(2);
    scene.SetFilter(object.id, NetObjectFilter::Spatial);
    scene.Place(object.id, 0.0);
    scene.bed.Server(object).SendTell(1);
    for (usize call = 0; call < NetRpcOutbox::MaxStreamCalls; ++call) {
        scene.bed.Server(object).SendFlash(-7);
        CHECK(scene.bed.last.held == (call < NetRpcOutbox::MaxUnreliable));
    }

    CHECK((scene.bed.Rpcs().HeldCalls() == NetRpcOutbox::MaxUnreliable + 1 && logs.warnings == 0));
    scene.Sync(2);
    CHECK(scene.bed.Got(StatRpcExecuted) == NetRpcOutbox::MaxUnreliable + 1);
}

// 판정을 기다리는 신뢰 RPC를 메모리가 없어 쥐지 못했다. 이미 받는 연결이 조용히 잃지 않는다.
TEST(NetServerInterestRpc_CallsLostBeforeTheJudgementAreTold) {
    ReplicationTypes types;
    NFailAllocator memory(types.allocator);
    ScopedNetAllocatorOverride scope(memory);
    uint32 failures = 0;
    for (usize attempt = 1;; ++attempt) {
        InterestBed scene(types, 1);
        const auto object = scene.bed.Add();
        scene.SetFilter(object.id, NetObjectFilter::Spatial);
        memory.FailOnAttempt(attempt);
        scene.bed.Server(object).SendTell(1);
        const bool isDone = memory.Attempts() < attempt;
        memory.DisableFailure();
        const bool isLost = scene.bed.last.drop == NetRpcDrop::NoMemory;
        CHECK((isLost || scene.bed.last.held));
        CHECK((scene.bed.Rpcs().FailureOf(scene.bed.Connection()) ==
               (isLost ? NetRpcOutboxFailure::Memory : NetRpcOutboxFailure::None)));
        failures += isLost ? 1 : 0;
        if (isDone) {
            CHECK(!isLost);
            break;
        }

        REQUIRE(attempt < 50);
    }

    CHECK(failures > 0);
}

} // namespace net_server_interest_rpc_tests_file
} // namespace rocks::net::test
