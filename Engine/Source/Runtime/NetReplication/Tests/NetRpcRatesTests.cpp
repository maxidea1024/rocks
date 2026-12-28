#include "../Private/NetRpcRates.h"
#include "NetReplicationTestSupport.h"

#include <ReflectionTestFixtures/RpcFixture.generated.h>
#include <TestSupport/NFailAllocator.h>

// RPC 빈도 한도의 시험이다(Docs/Design/GameNetworking 8.5·8.16절).
namespace rocks::net::test {
namespace net_rpc_rates_tests_file {

using reflection_fixture::RpcCommands;
using reflection_fixture::RpcModel;
using reflection_fixture::RpcModelChild;
using rocks::test::NFailAllocator;

constexpr uint64 MsNs = 1'000'000;
constexpr uint64 Start = 5'000 * MsNs;

template <class T>
const NetRpcSchema& RpcOf(const ReplicationTypes& types, StringView name) noexcept {
    const NetTypeSchema& type = *types.table.At(types.table.Find(TypeIdOf<T>()));
    for (const NetRpcSchema& rpc : type.Rpcs()) {
        if (StringView(rpc.function->name.Data(), rpc.function->name.Size()) == name) {
            return rpc;
        }
    }

    CHECK(false);
    return type.Rpcs()[0];
}

// 연결 전체의 한도에는 걸리지 않는 설정이다.
NetRpcSettings Wide() noexcept {
    return {.maxPerSecond = 1.0e9, .maxBytesPerSecond = 1.0e12};
}

uint32 TakeAll(NetRpcRates& rates, uint32 rpc, uint64 nowNs, uint32 cost = 1) noexcept {
    uint32 count = 0;
    while (count < 100'000 && rates.TryTake(rpc, cost, nowNs)) {
        ++count;
    }

    return count;
}

TEST(NetRpcRates_BurstsAndRefills) {
    ReplicationTypes types;
    NetRpcRates rates(Wide());
    // 초당 10번, 한꺼번에 4번이다.
    const uint32 aim = rates.Find(RpcOf<RpcModel>(types, "RequestAim")).Value();
    CHECK(TakeAll(rates, aim, Start) == 4);
    CHECK(!rates.TryTake(aim, 1, Start + 99 * MsNs));
    CHECK(rates.TryTake(aim, 1, Start + 101 * MsNs));
    CHECK(!rates.TryTake(aim, 1, Start + 101 * MsNs));
    // 오래 쉬어도 burst까지만 찬다.
    CHECK(TakeAll(rates, aim, Start + 60'000 * MsNs) == 4);
    // 시각이 돌아가도 채우지 않는다.
    CHECK(!rates.TryTake(aim, 1, Start));
}

TEST(NetRpcRates_DefaultsComeFromTheSettings) {
    ReplicationTypes types;
    NetRpcSettings settings = Wide();
    settings.defaultRate = 5.0;
    settings.defaultBurst = 7;
    NetRpcRates rates(settings);
    const uint32 boost = rates.Find(RpcOf<RpcModelChild>(types, "Boost")).Value();
    const uint32 step = rates.Find(RpcOf<RpcCommands>(types, "Step")).Value();
    CHECK(TakeAll(rates, boost, Start) == 7);
    CHECK(TakeAll(rates, step, Start) == 20'000); // NetRateLimit의 2배다

    // 설정은 바로 듣는다. 적어 둔 한도에는 닿지 않는다.
    settings.defaultRate = 100.0;
    settings.defaultBurst = 0; // 0이어도 하나는 간다
    rates.SetSettings(settings);
    CHECK(TakeAll(rates, boost, Start + 1'000 * MsNs) == 1);
    CHECK(TakeAll(rates, step, Start + 1'000 * MsNs) == 10'000);
}

// 물려받은 RPC는 어느 타입으로 불러도 한 한도를 쓴다. 객체를 바꿔 가며 불러도 늘지 않는다.
TEST(NetRpcRates_InheritedRpcsShareTheLimit) {
    ReplicationTypes types;
    NetRpcRates rates(Wide());
    const uint32 base = rates.Find(RpcOf<RpcModel>(types, "RequestAim")).Value();
    CHECK(rates.Find(RpcOf<RpcModelChild>(types, "RequestAim")).Value() == base);
    CHECK(rates.Find(RpcOf<RpcModelChild>(types, "Boost")).Value() != base);
    CHECK(rates.Find(RpcOf<RpcModel>(types, "RequestAim")).Value() == base);
}

TEST(NetRpcRates_TheConnectionHasItsOwnLimits) {
    ReplicationTypes types;
    NetRpcSettings settings = Wide();
    settings.maxPerSecond = 10.0;
    NetRpcRates counted(settings);
    const uint32 step = counted.Find(RpcOf<RpcCommands>(types, "Step")).Value();
    const uint32 wave = counted.Find(RpcOf<RpcCommands>(types, "Wave")).Value();
    for (uint32 turn = 0; turn < 10; ++turn) {
        CHECK(counted.TryTake(step, 1, Start) && counted.TryTake(wave, 1, Start));
    }

    CHECK((!counted.TryTake(step, 1, Start) && !counted.TryTake(wave, 1, Start)));
    CHECK(TakeAll(counted, wave, Start + 550 * MsNs) == 5);

    // 큰 것도 조금이라도 남았으면 간다. 넘은 만큼 뒤에 갚는다.
    settings = Wide();
    settings.maxBytesPerSecond = 100.0;
    NetRpcRates sized(settings);
    const uint32 upload = sized.Find(RpcOf<RpcCommands>(types, "Upload")).Value();
    CHECK(sized.TryTake(upload, 1'000, Start)); // 200이 800 모자란 것이 된다
    CHECK(!sized.TryTake(upload, 1, Start + 7'990 * MsNs));
    CHECK(sized.TryTake(upload, 1, Start + 8'010 * MsNs));
}

TEST(NetRpcRates_ReturnsEverythingItTook) {
    ReplicationTypes types;
    NetRpcSettings settings = Wide();
    settings.maxPerSecond = 2.0;
    settings.maxBytesPerSecond = 10.0;
    NetRpcRates rates(settings);
    const uint32 aim = rates.Find(RpcOf<RpcModel>(types, "RequestAim")).Value();
    for (uint32 turn = 0; turn < 100; ++turn) {
        CHECK(rates.TryTake(aim, 500, Start));
        rates.Return(aim, 500);
    }

    CHECK(TakeAll(rates, aim, Start) == 4);
}

uint32 Receive(NetRpcRates& rates, uint32 rpc, uint32 count, uint64 nowNs,
               uint32 cost = 1) noexcept {
    uint32 flagged = 0;
    for (uint32 turn = 0; turn < count; ++turn) {
        const bool whole = rates.NoteItem(cost, nowNs);
        flagged += rates.NoteCall(rpc, nowNs) || whole ? 1 : 0;
    }

    return flagged;
}

void Forget(NetRpcRates& rates, uint32 rpc) noexcept {
    rates.ForgetItem(1);
    rates.ForgetCall(rpc);
}

// 한 구간의 넘침은 회선이 멈췄다 풀린 것일 수 있다.
TEST(NetRpcRates_FloodNeedsTwoIntervalsInARow) {
    ReplicationTypes types;
    NetRpcRates rates(Wide(), Start);
    const uint32 aim = rates.Find(RpcOf<RpcModel>(types, "RequestAim")).Value();
    constexpr uint32 Limit = 10 * 4 + 4;
    CHECK(Receive(rates, aim, 1'000, Start) == 0);
    // 이어진 구간에서 한도를 넘는 것부터다.
    CHECK(Receive(rates, aim, Limit, Start + 1'500 * MsNs) == 0);
    CHECK(Receive(rates, aim, 3, Start + 1'999 * MsNs) == 3);
    // 구간의 경계는 처음 받은 때에서 1 s마다다. 넘지 않은 구간이 끼면 처음부터다.
    CHECK(Receive(rates, aim, Limit, Start + 2'000 * MsNs) == 0);
    CHECK(Receive(rates, aim, 1'000, Start + 3'000 * MsNs) == 0);
    // 비어 있는 구간도 넘지 않은 것이다.
    CHECK(Receive(rates, aim, 1'000, Start + 5'100 * MsNs) == 0);
    CHECK(Receive(rates, aim, Limit + 1, Start + 6'200 * MsNs) == 1);
}

TEST(NetRpcRates_FloodCountsTheWholeConnection) {
    ReplicationTypes types;
    NetRpcSettings settings = Wide();
    settings.maxPerSecond = 10.0;
    settings.floodFactor = 3.0;
    NetRpcRates counted(settings, Start);
    const uint32 step = counted.Find(RpcOf<RpcCommands>(types, "Step")).Value();
    const uint32 wave = counted.Find(RpcOf<RpcCommands>(types, "Wave")).Value();
    CHECK(Receive(counted, step, 51, Start) == 0);
    CHECK((Receive(counted, step, 25, Start + 1'000 * MsNs) == 0 &&
           Receive(counted, wave, 25, Start + 1'000 * MsNs) == 0));
    CHECK(Receive(counted, wave, 1, Start + 1'000 * MsNs) == 1);

    settings = Wide();
    settings.maxBytesPerSecond = 100.0;
    settings.floodFactor = 3.0;
    NetRpcRates sized(settings, Start);
    const uint32 upload = sized.Find(RpcOf<RpcCommands>(types, "Upload")).Value();
    // 부를 수 있던 것은 2 s 어치와 가장 큰 인자 하나, 그 뒤 1 s에 125다.
    constexpr uint32 Burst = 200 + NetRpcMaxLargeBytes;
    CHECK(Receive(sized, upload, 1, Start, Burst - 500) == 0);
    CHECK(Receive(sized, upload, 1, Start + 1'000 * MsNs, 625) == 0);
    CHECK(Receive(sized, upload, 1, Start + 1'000 * MsNs, 1) == 1);
}

// 한도가 아주 작은 RPC를 몇 번 더 부른 것만으로 닫지 않는다.
TEST(NetRpcRates_SmallLimitsHaveAFloor) {
    ReplicationTypes types;
    NetRpcRates rates(Wide(), Start);
    const uint32 slow = rates.Find(RpcOf<RpcCommands>(types, "Slow")).Value();
    for (uint32 second = 0; second < 5; ++second) {
        CHECK(Receive(rates, slow, 32, Start + second * 1'000 * MsNs) == 0);
    }

    CHECK(Receive(rates, slow, 33, Start + 5'000 * MsNs) == 0);
    CHECK(Receive(rates, slow, 33, Start + 6'000 * MsNs) == 1);
}

// 자리가 없어 다시 보내게 한 것은 받은 것이 아니다.
TEST(NetRpcRates_ForgottenOnesAreNotCounted) {
    ReplicationTypes types;
    NetRpcRates rates(Wide(), Start);
    const uint32 slow = rates.Find(RpcOf<RpcCommands>(types, "Slow")).Value();
    CHECK(Receive(rates, slow, 33, Start) == 0);
    Forget(rates, slow); // 이제 넘지 않았다
    CHECK(Receive(rates, slow, 33, Start + 1'000 * MsNs) == 0);
    for (uint32 turn = 0; turn < 100; ++turn) {
        CHECK(Receive(rates, slow, 1, Start + 2'000 * MsNs) == 0);
        Forget(rates, slow);
    }

    CHECK(Receive(rates, slow, 32, Start + 2'100 * MsNs) == 0);
    CHECK(Receive(rates, slow, 1, Start + 2'100 * MsNs) == 1);
}

// 시작을 기다리거나 회선이 멈춘 동안 한도 안에서 부른 것은 한꺼번에 와도 넘친 것이 아니다.
TEST(NetRpcRates_BacklogsAreNotFloods) {
    ReplicationTypes types;
    NetRpcRates rates(Wide(), Start);
    const uint32 aim = rates.Find(RpcOf<RpcModel>(types, "RequestAim")).Value();
    // 초당 10개씩 40 s 동안 쌓인 것이 두 구간에 온다.
    CHECK(Receive(rates, aim, 202, Start + 40'000 * MsNs) == 0);
    CHECK(Receive(rates, aim, 202, Start + 41'000 * MsNs) == 0);
    // 그보다 많으면 넘친 것이다. 부를 수 있던 것은 4 + 41 s x 12.5다.
    CHECK(Receive(rates, aim, 112, Start + 41'000 * MsNs) == 0);
    CHECK(Receive(rates, aim, 1, Start + 41'000 * MsNs) == 1);

    // 아무리 오래 조용했어도 120 s만큼이다.
    NetRpcRates quiet(Wide(), Start);
    const uint32 late = quiet.Find(RpcOf<RpcModel>(types, "RequestAim")).Value();
    CHECK(Receive(quiet, late, 1'000, Start + 1'000'000 * MsNs) == 0);
    CHECK(Receive(quiet, late, 216, Start + 1'001'000 * MsNs) == 0);
    CHECK(Receive(quiet, late, 1, Start + 1'001'000 * MsNs) == 1);
}

TEST(NetRpcRates_RunsOutOfMemoryCleanly) {
    ReplicationTypes types;
    NFailAllocator failing(types.allocator);
    ScopedNetAllocatorOverride scope(failing);
    const NetRpcSchema& step = RpcOf<RpcCommands>(types, "Step");
    const NetRpcSchema& wave = RpcOf<RpcCommands>(types, "Wave");
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 10; ++attempt) {
        NetRpcRates rates(Wide());
        failing.FailOnAttempt(attempt);
        const auto first = rates.Find(step);
        failing.DisableFailure();
        if (first) {
            break;
        }

        ++failures;
        CHECK(first.Error() == ErrorCode::OutOfMemory);
        CHECK((rates.Find(wave).Value() == 0 && rates.Find(step).Value() == 1));
    }

    CHECK(failures >= 2);
}

} // namespace net_rpc_rates_tests_file
} // namespace rocks::net::test
