#include "NetRpcEventTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetObjectOrigin.h>
#include <TestSupport/NFailAllocator.h>

// 서버가 아직 보낼 수 없는 호출을 쥐는 시험이다(Docs/Design/GameNetworking 8.11절의 "쥐기").
namespace rocks::net::test {
namespace net_rpc_hold_tests_file {

using reflection_fixture::RpcEvents;
using rocks::test::NFailAllocator;

constexpr uint64 MsNs = RpcEventBed::MsNs;

// 등록하지 않은 객체다. 곧 등록될 것으로 해 둔다.
RpcEventBed::Object MakePending(RpcEventBed& bed) noexcept {
    RpcEventBed::Object object{.root = bed.server.Make<RpcEvents>()};
    bed.Expect(object.root.Handle(), object.root.Handle());
    return object;
}

void Register(RpcEventBed& bed, RpcEventBed::Object& object) noexcept {
    bed.Forget(object.root.Handle());
    object.id = bed.Register(object.root.Handle(), {});
}

void Show(RpcEventBed& bed, const RpcEventBed::Object& object, ObjectHandle other) noexcept {
    const SoftObjectRef<> none(NetAllocator());
    bed.Server(object).SendShow(WeakObjectRef<Object>(other), Name(), {}, none);
}

// 객체 하나에 부른 신뢰 RPC가 이 순서로 돌았다. Show는 0, Point는 -1을 적는다.
template <usize Count>
bool Ran(RpcEventBed& bed, const RpcEventBed::Object& object,
         const int32 (&values)[Count]) noexcept {
    const RpcEvents* mine = bed.On(object);
    bool same = mine != nullptr && mine->log.Size() == Count;
    for (usize at = 0; same && at < Count; ++at) {
        same = mine->log[at] == values[at];
    }

    return same;
}

TEST(NetRpcHold_CallsBeforeTheRegistrationArrive) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.clients = 2});
    auto object = MakePending(bed);
    bed.Server(object).SendTell(1);
    CHECK((bed.last.held && bed.last.drop == NetRpcDrop::None));
    bed.Server(object).SendFlash(9);
    bed.Server(object).SendTell(2);
    CHECK((bed.Rpcs().HeldCalls() == 3 && bed.Sent(StatRpcQueued) == 0 && bed.IsBalanced()));
    (void)bed.Sync();
    CHECK((bed.Rpcs().HeldCalls() == 3 && bed.IsBalanced()));

    // 등록했지만 받을 연결은 첫 패스가 정한다.
    Register(bed, object);
    bed.Server(object).SendTell(3);
    CHECK(bed.last.held);
    CHECK((bed.Sync() == 2 && bed.Rpcs().HeldCalls() == 0));
    for (uint32 at = 0; at < 2; ++at) {
        const RpcEvents* mine = bed.On(object, at);
        REQUIRE((mine != nullptr && mine->log.Size() == 4));
        CHECK((mine->log[0] == 1 && mine->log[1] == 2 && mine->log[2] == 3 && mine->log[3] == 9));
    }

    CHECK((bed.lastHeld.drop == NetRpcDrop::None && bed.Sent(StatRpcQueued) == 4));
    // 이제 바로 간다.
    bed.Server(object).SendTell(4);
    CHECK((!bed.last.held && bed.last.drop == NetRpcDrop::None));
}

// 부른 때의 값이다. 뒤에 바꾼 것은 보이지 않는다. 받을 연결이 없으면 그때 센다.
TEST(NetRpcHold_ArgumentsAreTheOnesOfTheCall) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    auto object = MakePending(bed);
    {
        Array<uint8> bytes(types.allocator);
        REQUIRE(bytes.TryResize(300));
        bytes[299] = 7;
        bed.Server(object).SendLoad(bytes);
        bytes[299] = 8;
    }

    bed.Server(object).SendAnswer(1);
    CHECK((bed.last.held && bed.Rpcs().HeldCalls() == 2));
    Register(bed, object);
    (void)bed.Sync(NetMaxBodyBytes);
    const RpcEvents* mine = bed.On(object);
    REQUIRE((mine != nullptr && mine->blob.Size() == 300));
    CHECK((mine->blob[299] == 7 && mine->log.Size() == 1));
    CHECK((bed.lastHeld.drop == NetRpcDrop::NoOwner && bed.CallDrops(NetRpcDrop::NoOwner) == 1));
}

// 등록되지 않을 객체와, 기다리다 그렇게 된 객체다. 보낼 수 없는 것은 부른 자리에서 안다.
TEST(NetRpcHold_ObjectsThatNeverRegisterLoseTheirCalls) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.settings = {.maxLargeBytes = 0}});
    RpcEventBed::Object stranger{.root = bed.server.Make<RpcEvents>()};
    bed.Server(stranger).SendTell(1);
    CHECK((bed.last.drop == NetRpcDrop::NotRegistered && !bed.last.held));

    const auto object = MakePending(bed);
    bed.Server(object).SendTell(1);
    bed.Server(object).SendFlash(2);
    Array<uint8> bytes(types.allocator);
    REQUIRE(bytes.TryResize(1'500));
    bed.Server(object).SendLoad(bytes);
    CHECK((bed.last.drop == NetRpcDrop::TooLarge && !bed.last.held));
    REQUIRE(bytes.TryResize(2'001));
    bed.Server(object).SendLoad(bytes);
    CHECK((bed.last.drop == NetRpcDrop::BadArgument && bed.last.parameter == StringView("bytes")));
    CHECK(bed.Rpcs().HeldCalls() == 2);
    bed.Forget(object.root.Handle());
    CHECK((bed.Sync() == 0 && bed.Rpcs().HeldCalls() == 0));
    CHECK(bed.CallDrops(NetRpcDrop::NotRegistered) == 3);
    CHECK(bed.lastHeld.drop == NetRpcDrop::NotRegistered);
}

// 비신뢰는 수명까지만 기다린다. 그래도 한 번은 해 본다.
TEST(NetRpcHold_UnreliableCallsExpire) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    auto object = MakePending(bed);
    bed.Server(object).SendFlash(1);
    bed.Server(object).SendTell(2);
    bed.now += 500 * MsNs;
    bed.Pass();
    CHECK(bed.Rpcs().HeldCalls() == 2);
    bed.Pass();
    CHECK((bed.Rpcs().HeldCalls() == 1 && bed.CallDrops(NetRpcDrop::UnreliableExpired) == 1));

    // 늦게 불린 것은 등록과 함께 간다.
    bed.Server(object).SendFlash(3);
    bed.now += 500 * MsNs;
    Register(bed, object);
    (void)bed.Sync();
    CHECK(Ran(bed, object, {2, 3}));
}

TEST(NetRpcHold_TooManyCallsAreRefused) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    auto object = MakePending(bed);
    for (int32 value = 0; value < 40; ++value) {
        bed.Server(object).SendTell(value);
        CHECK((bed.last.held == (value < 32)));
    }

    CHECK((bed.last.drop == NetRpcDrop::TooEarly && bed.CallDrops(NetRpcDrop::TooEarly) == 8));
    // 다른 객체의 몫은 따로다.
    auto other = MakePending(bed);
    Array<uint8> bytes(types.allocator);
    REQUIRE(bytes.TryResize(1'000));
    uint32 kept = 0;
    for (uint32 call = 0; call < 20; ++call) {
        bed.Server(other).SendLoad(bytes);
        kept += bed.last.held ? 1 : 0;
    }

    CHECK((kept == 16 && bed.CallDrops(NetRpcDrop::TooEarly) == 12));
    CHECK(bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::None);
    Register(bed, object);
    Register(bed, other);
    bed.Pass();
    bed.Drain(0, NetMaxBodyBytes);
    CHECK((bed.Heard(object, 0, 32) && bed.HeardCount(other) == 16));
}

// 인자가 등록되지 않은 객체를 가리킨다. 등록되면 그 번호로 간다. 뒤의 것도 순서를 지킨다.
TEST(NetRpcHold_ArgumentsWaitForTheirObjects) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto object = bed.Add();
    const auto apart = bed.Add();
    auto other = MakePending(bed);
    Show(bed, object, other.root.Handle());
    CHECK(bed.last.held);
    bed.Server(object).SendTell(5);
    CHECK(bed.last.held);
    bed.Server(object).SendFlash(6);
    bed.Server(apart).SendTell(7);
    CHECK(!bed.last.held); // 다른 객체는 기다리지 않는다
    (void)bed.Sync();
    CHECK((Ran(bed, object, {6}) && bed.Heard(apart, 7, 1)));
    CHECK(bed.Rpcs().HeldCalls() == 2);

    Register(bed, other);
    (void)bed.Sync();
    bed.Drain(); // 이제 그 생성이 도착하기를 기다린다
    CHECK(Ran(bed, object, {6, 0, 5}));
    REQUIRE(bed.On(other) != nullptr);
    CHECK(bed.On(object)->target == bed.On(other)->Handle());
    CHECK((bed.Sent(StatRpcUnresolvedArg) == 0 && bed.Got(StatRpcUnresolvedArg) == 0));
}

// 끝내 등록되지 않으면 null이다. 호출은 잃지 않는다.
TEST(NetRpcHold_ArgumentsThatNeverRegisterAreNull) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    const auto other = MakePending(bed);
    Show(bed, object, other.root.Handle());
    bed.Pass();
    CHECK(bed.Rpcs().HeldCalls() == 1);
    bed.Forget(other.root.Handle());
    (void)bed.Sync();
    CHECK((Ran(bed, object, {0}) && bed.On(object)->target.IsNull()));
    CHECK((bed.Sent(StatRpcUnresolvedArg) == 1 && logs.warnings == 1));

    // 등록될 것이라는데 5 s가 지났다.
    const auto late = MakePending(bed);
    Show(bed, object, late.root.Handle());
    bed.Elapse(4'999 * MsNs);
    CHECK(bed.Rpcs().HeldCalls() == 1);
    bed.now += MsNs;
    (void)bed.Sync();
    CHECK((Ran(bed, object, {0, 0}) && bed.Rpcs().HeldCalls() == 0));
    CHECK((bed.Sent(StatRpcUnresolvedArg) == 2 && logs.errors == 0));

    // 비신뢰는 수명까지다.
    bed.Server(object).SendPoint(WeakObjectRef<Object>(late.root.Handle()));
    CHECK(bed.last.held);
    bed.now += 99 * MsNs;
    bed.Pass();
    CHECK(bed.Rpcs().HeldCalls() == 1);
    bed.now += MsNs;
    (void)bed.Sync();
    CHECK(Ran(bed, object, {0, 0, -1}));
}

// 등록된 객체의 것은 상한 때문에 버리지 않는다. 절반에서 기다림을 푼다.
TEST(NetRpcHold_FullLinesStopWaitingForArguments) {
    for (const bool large : {false, true}) {
        ReplicationTypes types;
        RpcEventBed bed(types);
        const auto object = bed.Add();
        const auto other = MakePending(bed);
        Show(bed, object, other.root.Handle());
        Array<uint8> bytes(types.allocator);
        REQUIRE(bytes.TryResize(1'000));
        uint32 calls = 1;
        while (bed.Rpcs().HeldCalls() != 0 && calls < 100) {
            if (large) {
                bed.Server(object).SendLoad(bytes);
            } else {
                bed.Server(object).SendTell(static_cast<int32>(calls));
            }

            CHECK(bed.last.held);
            ++calls;
        }

        CHECK(calls == (large ? 10u : 16u));
        CHECK((bed.Sent(StatRpcUnresolvedArg) == 1 && bed.IsBalanced()));
        CHECK(bed.Sent(StatRpcQueued) == calls);
        bed.Drain(0, NetMaxBodyBytes);
        CHECK(bed.HeardCount(object) == calls);
        CHECK(bed.On(object)->log[0] == 0);
    }
}

// 등록한 객체에 더하는 중인 부분이 불렀다. 같은 루트의 신뢰 RPC는 그 뒤에 선다.
TEST(NetRpcHold_PartsBeingAddedHoldTheRest) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    RpcEventBed bed(types);
    const auto object = bed.Add();
    auto part = bed.server.Make<RpcEvents>();
    bed.Expect(part.Handle(), object.root.Handle());
    bed.server.Get(part).SendTell(1);
    CHECK(bed.last.held);
    // 인자를 기다리는 것보다 오래 쥔다. 다 끝난 부분의 것을 버리지 않는다.
    for (int32 value = 0; value < 60; ++value) {
        bed.Server(object).SendTell(value);
        CHECK(bed.last.held);
    }

    CHECK(bed.Rpcs().HeldCalls() == 61);
    REQUIRE(bed.server.replication.AddSubobject(object.id, part.Handle(), bed.server.context));
    bed.Forget(part.Handle());
    bed.Pass();
    CHECK(bed.Rpcs().HeldCalls() == 0);
    bed.Drain();
    const RpcEvents* theirs = bed.Client().Get<RpcEvents>(object.id, 1);
    REQUIRE(theirs != nullptr);
    CHECK((theirs->log.Size() == 1 && theirs->log[0] == 1 && bed.Heard(object, 0, 60)));

    // 흐름의 절반이 밀리면 그 부분의 것만 버리고 나머지를 보낸다. 연결은 이어진다.
    auto next = bed.server.Make<RpcEvents>();
    bed.Expect(next.Handle(), object.root.Handle());
    bed.server.Get(next).SendTell(1);
    constexpr int32 Half = static_cast<int32>(NetRpcOutbox::MaxStreamCalls / 2);
    for (int32 value = 1; value < Half - 1; ++value) {
        bed.Server(object).SendTell(59 + value);
        CHECK(bed.last.held);
    }

    CHECK((bed.Rpcs().HeldCalls() == Half - 1 && bed.CallDrops(NetRpcDrop::TooEarly) == 0));
    bed.Server(object).SendTell(59 + Half - 1);
    CHECK((bed.last.held && bed.Rpcs().HeldCalls() == 0));
    CHECK((bed.CallDrops(NetRpcDrop::TooEarly) == 1 && logs.errors == 0));
    bed.Drain();
    CHECK(bed.Heard(object, 0, 59 + Half));
    CHECK(bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::None);

    // 끝나지 않는 부분은 시간으로도 풀린다.
    constexpr uint64 WaitNs = NetRpcOutbox::MaxArgumentWaitMs * MsNs;
    bed.server.Get(next).SendTell(1);
    bed.Server(object).SendTell(59 + Half);
    bed.Elapse(WaitNs - 1);
    CHECK(bed.Rpcs().HeldCalls() == 2);
    bed.Elapse(1);
    CHECK((bed.Rpcs().HeldCalls() == 0 && bed.CallDrops(NetRpcDrop::TooEarly) == 2));
    bed.Drain();
    CHECK((bed.Heard(object, 0, 60 + Half) && bed.IsBalanced()));
}

// 이쪽이 멈춘 동안에는 등록도 판정도 나아가지 않았다. 신뢰 RPC는 그 뒤로 이어서 기다리고, 비신뢰
// RPC는 보통 시각으로 낡는다.
TEST(NetRpcHold_StallsDoNotEndTheWait) {
    ReplicationTypes types;
    for (const bool comes : {true, false}) {
        RpcEventBed bed(types);
        const auto object = bed.Add();
        auto other = MakePending(bed);
        Show(bed, object, other.root.Handle());
        bed.Server(object).SendPoint(WeakObjectRef<Object>(other.root.Handle()));
        bed.Elapse(50 * MsNs);
        CHECK(bed.Rpcs().HeldCalls() == 2);
        bed.now += 60'000 * MsNs;
        (void)bed.Sync();
        CHECK((Ran(bed, object, {-1}) && bed.Rpcs().HeldCalls() == 1));
        bed.Elapse((NetRpcOutbox::MaxArgumentWaitMs - 400) * MsNs);
        CHECK(bed.Rpcs().HeldCalls() == 1);
        if (comes) {
            Register(bed, other);
        } else {
            bed.Elapse(400 * MsNs);
            CHECK(bed.Rpcs().HeldCalls() == 0);
        }

        (void)bed.Sync();
        bed.Drain();
        CHECK(Ran(bed, object, {-1, 0}));
        CHECK(bed.On(object)->target.IsNull() == !comes);
        CHECK(bed.IsBalanced());
    }
}

// 비신뢰 RPC는 신뢰 RPC의 자리를 차지하지 않는다.
TEST(NetRpcHold_UnreliableCallsLeaveRoom) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    auto object = MakePending(bed);
    constexpr usize Limit = NetRpcOutbox::MaxUnreliable;
    for (usize at = 0; at < Limit; ++at) {
        bed.Server(object).SendFlash(-7);
        CHECK(bed.last.held);
    }

    bed.Server(object).SendFlash(-7);
    CHECK(bed.last.drop == NetRpcDrop::TooEarly);
    for (usize at = Limit; at < NetRpcOutbox::MaxHeldCalls; ++at) {
        bed.Server(object).SendTell(static_cast<int32>(at));
        CHECK(bed.last.held);
    }

    Register(bed, object);
    (void)bed.Sync();
    bed.Drain();
    CHECK(bed.HeardCount(object) == NetRpcOutbox::MaxHeldCalls);
}

// 기다리는 객체의 번호는 아직 모른다. 가장 길어도 들어가는 것만 쥔다. 들어갈지 모르는 것을 쥐었다가
// 버리면 약속을 어긴다.
TEST(NetRpcHold_SizesAreMeasuredAtTheirLongest) {
    ReplicationTypes types;
    RpcEventBed bed(types, {.settings = {.maxLargeBytes = 0}});
    const auto object = bed.Add();
    auto other = MakePending(bed);
    const auto gather = [&](usize count, ObjectHandle target) noexcept {
        Array<WeakObjectRef<Object>> objects(types.allocator);
        for (usize at = 0; at < count; ++at) {
            CHECK(objects.TryPushBack(WeakObjectRef<Object>(target)));
        }

        bed.Server(object).SendGather(objects);
        return bed.last;
    };
    // 이미 등록한 객체는 지금의 짧은 번호로 잰다.
    usize fits = 0;
    for (usize count = 200; count > 0 && fits == 0; --count) {
        const NetRpcSubmit result = gather(count, other.root.Handle());
        CHECK((result.held || result.drop == NetRpcDrop::TooLarge));
        fits = result.held ? count : 0;
    }

    REQUIRE(fits != 0);
    CHECK((fits == 200 || gather(fits + 1, object.root.Handle()).drop == NetRpcDrop::None));
    Register(bed, other);
    (void)bed.Sync(NetMaxBodyBytes);
    bed.Drain(0, NetMaxBodyBytes);
    CHECK((bed.CallDrops(NetRpcDrop::TooEarly) == 0 && bed.HeardCount(object) != 0));
    CHECK(bed.On(object)->log[0] == static_cast<int32>(fits));
}

// 처음 상태를 담지 못한 패스에서는 받을 연결을 모른다. 다음 패스까지 쥔다.
TEST(NetRpcHold_FailedPassesKeepTheCalls) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    uint32 kept = 0;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 200; ++attempt) {
        RpcEventBed bed(types);
        auto object = MakePending(bed);
        bed.Server(object).SendTell(1);
        Register(bed, object);
        failing.FailOnAttempt(attempt);
        bed.server.Pass(true);
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        bed.Rpcs().BeginPass(bed.now);
        kept += bed.Rpcs().HeldCalls() == 1 ? 1 : 0;
        CHECK(bed.CallDrops(NetRpcDrop::NoRecipient) == 0);
        (void)bed.Sync();
        (void)bed.Sync();
        CHECK(bed.Heard(object, 1, 1));
    }

    CHECK((finished && kept != 0));
}

// 할당마다 실패시킨다. 등록 전의 것은 약속한 연결이 없어 버리기만 하고, 등록한 뒤에 잃으면 받을
// 연결을 닫는다.
TEST(NetRpcHold_CallsWithoutMemoryAreNotSilent) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    enum class Step : uint8 {
        Call,     // 등록 전에 부른다
        CallLate, // 등록된 객체가 등록되지 않은 것을 가리킨다
        Deliver,  // 쥔 것을 보낸다
    };
    for (const Step step : {Step::Call, Step::CallLate, Step::Deliver}) {
        uint32 failures = 0;
        bool finished = false;
        for (uint64 attempt = 1; !finished && attempt < 100; ++attempt) {
            RpcEventBed bed(types);
            auto object = step == Step::CallLate ? bed.Add() : MakePending(bed);
            auto other = MakePending(bed);
            if (step == Step::Deliver) {
                Show(bed, object, other.root.Handle());
                Register(bed, object);
                Register(bed, other);
                bed.server.Pass();
            }

            failing.FailOnAttempt(attempt);
            if (step == Step::Deliver) {
                bed.Rpcs().BeginPass(bed.now);
            } else {
                Show(bed, object, other.root.Handle());
            }

            finished = failing.Attempts() < attempt;
            failing.DisableFailure();
            const bool lost = bed.CallDrops(NetRpcDrop::NoMemory) != 0 ||
                              bed.SendDrops(NetRpcDrop::NoMemory) != 0;
            const bool closes =
                bed.Rpcs().FailureOf(bed.Connection()) == NetRpcOutboxFailure::Memory;
            failures += lost ? 1 : 0;
            CHECK(lost != finished);
            CHECK(closes == (lost && step != Step::Call));
            CHECK(bed.IsBalanced());
            if (step != Step::Deliver) {
                Register(bed, other);
            }

            if (step == Step::Call) {
                Register(bed, object);
            }

            (void)bed.Sync();
            (void)bed.Sync();
            CHECK(bed.HeardCount(object) == (lost ? 0u : 1u));
        }

        CHECK((finished && failures >= 3));
    }
}

TEST(NetRpcHold_TheEndCountsWhatIsLeft) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    const auto first = MakePending(bed);
    const auto second = MakePending(bed);
    bed.Server(first).SendTell(1);
    bed.Server(second).SendFlash(2);
    bed.Rpcs().End();
    CHECK((bed.Rpcs().HeldCalls() == 0 && bed.CallDrops(NetRpcDrop::WorldEnded) == 2));
    bed.Server(first).SendTell(3);
    bed.Rpcs().SetHost(nullptr);
    CHECK((bed.CallDrops(NetRpcDrop::WorldEnded) == 3 && bed.IsBalanced()));
    // 물을 곳이 없으면 등록하지 않은 것은 모두 모르는 객체다.
    bed.Server(first).SendTell(4);
    CHECK(bed.last.drop == NetRpcDrop::NotRegistered);
}

// 딸린 것은 두 쪽이 저마다 움직인다. RPC를 보내지 않는다.
TEST(NetRpcHold_CompanionsTakeNoCalls) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    auto root = bed.server.Make<RpcEvents>();
    auto place = bed.server.Make<RpcEvents>();
    const NetBasePart parts[] = {{.object = place.Handle()}};
    const NetObjectOrigin origin{.prefab = Guid{1, 2}, .layout = 1, .root = 1, .companion = true};
    REQUIRE(bed.server.replication.Register(
        {.root = root.Handle(), .subobjects = parts, .origin = origin}, bed.server.context));
    bed.server.Get(root).SendTell(1);
    CHECK(bed.last.drop == NetRpcDrop::NotRegistered);
    bed.Pass();
    bed.server.Get(root).SendTell(2);
    CHECK((bed.last.drop == NetRpcDrop::NotRegistered && !bed.last.held));
}

} // namespace net_rpc_hold_tests_file
} // namespace rocks::net::test
