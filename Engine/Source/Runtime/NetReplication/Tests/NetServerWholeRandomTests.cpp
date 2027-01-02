#include "NetLevelTestSupport.h"
#include "NetRpcMeterChecks.h"
#include "NetSendLineTestSupport.h"
#include "NetServerWhyTestSupport.h"

#include <ReflectionTestFixtures/RpcFixture.generated.h>
#include <Base/InitializerList.h>
#include <Core/Hash/Fnv1a.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/NetStatRegistry.h>
#include <NetBase/Tests/NetJobWorkers.h>
#include <NetReplication/NetFilter.h>
#include <NetReplication/NetRpcOutbox.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 관심 관리 전체의 무작위 시험이다(Docs/Design/GameNetworking 7.32절). 기대값은 자리, 소유, 그룹,
// 필터의 답, 셀, 의존만으로 따로 셈한다. 엔진의 판정을 읽어 견주면 판정이 틀려도 함께 틀려
// 통과한다. 엔진에서 읽는 것은 연결이 어느 레벨을 올렸는지(LinkOf)뿐이고, 그것은
// NetLevelRandomTests.cpp가 본다.
namespace rocks::net::test {
namespace net_server_whole_random_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

constexpr uint32 Clients = 3;
constexpr uint32 Count = 14;
constexpr uint32 Groups = 2;
constexpr uint32 Filters = 2;
constexpr uint32 MaxKey = 3;
constexpr uint32 LevelMembers = 2;
constexpr uint32 MaxFlights = 24;
constexpr uint32 Nobody = ~uint32{0};
// 자리는 한 변이 이만큼인 정사각형 안이다(cm).
constexpr double Side = 6'000.0;
// 큰 신뢰 RPC는 부른 차례에 이것을 더한 크기다. 받는 쪽은 크기만 적으므로 차례를 되찾을 수 있다.
constexpr int32 LargeCall = 1'000;

// 두 값과 자리의 한쪽을 섞은 답이다. salt는 알리지 않고 바꾼다.
class SaltedFilter final : public NetFilter {
public:
    bool Allows(const NetFilterConnection& connection,
                const NetFilterObject& object) const noexcept override {
        return Answer(connection.filterData, object.filterData,
                      object.hasPlace ? object.place.x : -1.0);
    }

    bool Answer(uint32 mine, uint32 theirs, double x) const noexcept {
        return ((mine * 5 + theirs + salt) % 3 == 0) == (x < Side / 2.0);
    }

    uint32 SlicePasses() const noexcept override {
        return slices;
    }

    bool UsesLeaveDelay() const noexcept override {
        return delays;
    }

    uint32 slices = 1;
    bool delays = false;
    uint32 salt = 0;
};

// 시험이 뜻을 잃지 않았는지 보는 수다.
struct Seen {
    uint64 in = 0;           // 있어야 해서 본 짝
    uint64 out = 0;          // 없어야 해서 본 짝
    uint64 shut = 0;         // 문이 닫혀 본 짝
    uint64 hidden = 0;       // 가깝지만 셀이 없어 본 짝
    uint64 brought = 0;      // 의존만으로 있어야 해서 본 짝
    uint64 kept = 0;         // 같은 객체로 남은 짝
    uint64 calls = 0;        // 빠짐없이 와야 해서 본 신뢰 RPC
    uint64 loud = 0;         // 온 비신뢰 RPC
    uint64 together = 0;     // IsSeenWith로 본 짝
    uint64 whys = 0;         // 읽은 net.why
    uint64 blocks = 0;       // 막은 까닭을 따로 셈한 것과 견준 짝
    uint64 stays = 0;        // 떠남 지연이나 1.1배 안이라 아직 남아야 해서 본 짝
    uint64 stops = 0;        // 1.1배 띠나 셀 때문에 새로 들지 않아야 해서 본 짝
    uint64 asks = 0;         // 값이나 이름이 바뀌어 바로 물어야 해서 본 짝
    uint64 levels = 0;       // 까닭을 읽은 레벨의 구성원
    uint32 rejoined = 0;     // 다시 접속한 수
    uint32 shortages = 0;    // 실패한 할당
    uint32 lost = 0;         // 잃거나 늦은 패킷
    uint32 large = 0;        // 신뢰 메시지
    uint32 slowestQuiet = 0; // 조용해진 뒤 끝날 때까지의 패스
    uint64 sharedFields = 0; // 작업이 양자화한 필드
    uint64 keptFields = 0;   // 게임 스레드가 양자화한 필드
    uint32 manyJobs = 0;     // 양자화의 작업이 둘 이상이던 패스
    uint32 manyBatches = 0;  // 양자화의 묶음이 둘 이상이던 패스
};

struct SceneDesc {
    uint32 seed = 1;
    // 진단을 모두 부른다. 부르지 않아도 같은 패킷이 나가야 한다.
    bool asks = true;
    // 쓰지 않는 자리를 놓지 않는다. 역시 같은 패킷이 나가야 한다.
    bool keepsPages = false;
    // 있으면 모든 연결의 패킷을 이것의 작업으로 함께 쓴다. 어느 방식이든 같은 패킷이 나가야 한다.
    NetJobRunner* jobs = nullptr;
    // 있으면 판정만 이것의 작업으로 나눈다. 없으면 jobs를 쓴다.
    NetJobRunner* judges = nullptr;
    // 레코드 이만큼마다 하나에 상태의 합을 싣고 받는 쪽이 견준다. 0이면 싣지 않는다.
    uint32 checksumInterval = 0;
    // 객체와 필드마다 보낸 bit를 잰다. 켜면 작업이 그 기록의 자리를 잡는다.
    bool measuresFields = false;
};

class WholeScene {
public:
    WholeScene(ReplicationTypes& types, const SceneDesc& desc) noexcept
        : types_(types), random_(desc.seed), asks_(desc.asks), jobs_(desc.jobs),
          measuresFields_(desc.measuresFields), checksum_(desc.checksumInterval != 0),
          host_(types, {.maxObjects = 64,
                        .checksumInterval = desc.checksumInterval,
                        .skipUntouched = desc.seed % 2 == 0}) {
        constexpr double Ticks[] = {100.0, 50.0, 1'000.0 / 60.0};
        constexpr uint32 Refines[] = {66, 66, 0, 250};
        constexpr uint32 Delays[] = {200, 200, 0, 500};
        tickMs_ = Ticks[desc.seed % 3];
        host_.server.tickMs = tickMs_;
        host_.server.judges = desc.judges != nullptr ? desc.judges : desc.jobs;
        Server().SetKeepsPages(desc.keepsPages);
        // 한 패스에 몇 개만 바뀌므로 작업과 묶음을 줄인다. 크기는 나가는 것과 무관하다.
        Server().LimitCaptureBatches(1 + desc.seed % 3, 2 + desc.seed % 2);
        Server().SetTrafficDetail(measuresFields_);
        // 쪽지는 작업 안에서 메모리를 쓴다. 절반의 판은 쪽지 없이 쓴다.
        host_.server.takesNotes = measuresFields_;
        const uint32 refineMs = Refines[Below(4)];
        const uint32 delayMs = Delays[Below(4)];
        Interest().SetSettings({.cellSize = Below(2) == 0 ? 700.0 : 5'000.0,
                                .refineMs = refineMs,
                                .leaveDelayMs = delayMs,
                                .cellWaitMs = CellWaitMs});
        // 전체 판정은 이만큼의 패스마다 한 번이다(7.17절).
        full_ = math::Max(static_cast<uint32>(refineMs / tickMs_ + 0.5), 1u);
        // 떠나기를 시작하는 전체 판정까지 한 바퀴고, 지연이 지난 뒤의 전체 판정까지 기다린다. 때는
        // ms로 자르므로 1을 더한다.
        const double turnMs = full_ * tickMs_;
        delayMs_ = delayMs;
        leave_ = full_ + full_ * Ceil((delayMs + 1) / turnMs);
        filterLeave_ = Ceil((delayMs + 1) / tickMs_);

        // 연결을 더하는 host_의 받는 쪽은 쓰지 않는다.
        Server().RemoveConnection(host_.connection);
        Server().Rpcs().Configure({}, &host_.server.stats);
        for (uint32 at = 0; at < Groups; ++at) {
            auto added = Server().AddGroup(at == 0 ? "One" : "Two");
            REQUIRE(added);
            groups_[at] = added.Value();
        }

        for (uint32 at = 0; at < Filters; ++at) {
            constexpr uint32 Slices[] = {1, 3, 9};
            filters_[at].slices = Slices[Below(3)];
            filters_[at].delays = Below(2) == 0;
            auto name = host_.server.registry.Names()->TryIntern(at == 0 ? "First" : "Second");
            REQUIRE(name);
            names_[at] = name.Value();
            ToggleFilter(at);
        }

        for (uint32 at = 0; at < Clients; ++at) {
            Join(at);
        }

        for (Item& item : items_) {
            Create(item);
        }
    }

    ~WholeScene() {
        for (uint32 at = 0; at < Clients; ++at) {
            Server().RemoveConnection(guests_[at].connection);
        }

        for (uint32 at = 0; at < Filters; ++at) {
            Server().RemoveFilter(names_[at]);
        }
    }

    // 바꾸며 돌고, 조용해진 뒤 두 쪽을 견준다. 어긋나면 까닭을 적고 거짓이다.
    bool Run(uint32 steps) noexcept {
        for (uint32 step = 0; step < steps; ++step) {
            for (uint32 change = Below(4); change != 0; --change) {
                Change();
            }

            Wander();
            for (uint32 call = Below(3); call != 0; --call) {
                CallSome();
            }

            // 콘솔은 패스 사이에 돈다. 바꾼 것을 아직 판정하지 않았다.
            if (asks_ && step % 4 == 0 && !AskBetween()) {
                printf("  step %u, before its pass\n", step);
                return false;
            }

            if (!Pass(true)) {
                printf("  step %u\n", step);
                return false;
            }
        }

        return Settle() && Agrees();
    }

    // 마지막 통계와 많이 쓴 것의 글이 든 값이다.
    uint64 DigestStats() noexcept {
        uint64 all = 0;
        for (uint32 index = 0; index < NetStatRegistry::Count(); ++index) {
            const NetStat& stat = NetStatRegistry::At(index);
            if (stat.Scope() == NetStatScope::Host && stat.Kind() == NetStatKind::Counter) {
                all = all * 31 + host_.server.stats.Total(stat);
            }
        }

        StringBuilder<4096> text(system_);
        for (const NetTrafficView view :
             {NetTrafficView::Schemas, NetTrafficView::Objects, NetTrafficView::Fields}) {
            CHECK(Server().DescribeTraffic(view, 0, text));
        }

        CHECK(Server().RpcMeter().Describe({}, text));
        const StringView written = text.View();
        CHECK(written.Contains("RpcEvents"));
        return all * 31 + Fnv1a64(written);
    }

    // 보낸 byte가 모두 든 값이다.
    uint64 digest = 0;
    Seen seen;

private:
    static constexpr uint32 CellWaitMs = 700;

    struct Item {
        RootRef<RpcEvents> root;
        NetObjectId id{}; // null이면 자리가 없어 아직 등록하지 못했다
        NetObjectFilter filter = NetObjectFilter::Always;
        bool keep = false;
        uint32 owner = Nobody;
        uint32 group = Nobody;
        uint32 name = 0;
        uint32 value = 0;
        bool hasPlace = false;
        bool teleports = false;
        Vec3d place{};
        Vec3d drift{}; // 한 패스에 움직이는 거리다
        double range = 1'000.0;
        bool counts = true; // 묶음의 반경에 넣는다
        bool needsCell = false;
        uint32 parent = Nobody;
        bool brings[Count] = {}; // 의존의 대상이다
        int32 called = 0;
        int32 flashed = 0;
        // 마지막에 넣은 묶음이다. 바뀐 때만 알린다.
        uint32 lastRoot = Nobody;
        Vec3d lastOffset{};
        uint32 lastJudge = Nobody;
        bool hasJoined = false; // 이번 패스에 묶음에 새로 든 것이 있다
    };

    // 자리와 설정만으로 셈한, 막거나 막지 않는 것이다. net.why의 글과 견준다.
    struct Facts {
        bool isHeld = false;       // 소유하거나 고정한 묶음이다
        bool isPinned = false;     // 고정한 묶음이다
        bool isInside = false;     // 반경 안이다
        bool isKeptInside = false; // 1.1배 안이다
        bool isOutside = false;    // 1.1배 밖이다
        bool isBeyond = false;     // 반경 밖이다
        bool hasCells = true;      // 셀이 모두 있다
        bool isBlocked = false;    // 셀이 확실히 막는다
        bool isBrought = false;
        bool mayBeBrought = false; // 문이 닫힌 구성원을 끌어오려는 것도 넣는다
    };

    // 객체 하나와 접속자 하나다.
    struct Pair {
        // 이어진 패스의 수다.
        uint32 sure = 0;    // 가까워야 한다
        uint32 distant = 0; // 가까울 까닭이 없다
        uint32 blocked = 0; // 셀이 막는다
        uint32 alone = 0;   // 아직 남아 있을 수 있는 원본도 끌어오지 않는다
        bool mustBeIn = false;
        bool mustBeOut = false;
        bool mustStay = false; // 까닭이 없어졌지만 아직 나갈 때가 아니다
        bool mustWait = false; // 받지 않던 것이 들 까닭이 없다
        // 앞 패스에 문이 열린 채 받았는지다.
        bool has = false;
        bool wasOpen = false;
        bool isTouched = false; // 패스 사이에 소유했다
        // 필터에 바로 물어야 한다. 이름이 새것이면 떠남 지연도 없다.
        bool isAsked = false;
        bool isNew = false;
        // 까닭이 한 바퀴 넘게 이어졌는지와, 그것이 없어진 때다.
        bool wasSettled = false;
        double lostAtMs = 0.0;
        Facts facts;
        bool isShutBrought = false; // 끌어오는 것이 이 객체의 문에 막혔다
        // 계속 있어야 하는 동안 받는 쪽에 있던 객체다.
        ObjectHandle instance{};
        // 받는 쪽의 기록을 어디까지 읽었는지다.
        ObjectHandle readOn{};
        usize read = 0;
        int32 lastCall = 0;
        int32 lastFlash = 0;
        // 다음에 와야 하는 신뢰 RPC다. 0이면 빠질 수 있다.
        int32 nextCall = 0;
    };

    struct Flight {
        TestPacket packet;
        uint32 arrivesAt = 0;
        uint32 resolvesAt = 0;
        bool isUsed = false;
        bool isNew = false; // 썼지만 아직 보내지 않았다
        bool isHandled = false;
        bool isReceived = false;
        bool isLost = false;
    };

    struct Guest {
        explicit Guest(Allocator& allocator) noexcept : stamps(allocator) {
        }

        UniquePtr<LevelRig> rig;
        uint32 connection = 0;
        uint32 serials[MaxKey + 1] = {};
        bool holds[MaxKey + 1] = {};
        bool hasLostCell = false; // 이번 패스에 내렸다고 들었다
        bool isMember[Groups] = {};
        uint32 value = 0;
        bool hasView = true;
        Vec3d view{};
        uint32 pins[2] = {Nobody, Nobody};
        // 패스마다 보낼 수 있는 byte 수다. 0이면 넉넉하다.
        uint32 rate = 0;
        int64 budget = 0;
        Flight flights[MaxFlights];
        uint64 nextNumber = 1;
        uint64 lastReceived = 0;
        // 보내 둔 메시지마다의 패킷 번호다.
        Array<uint64> stamps;
        uint32 pendingMessages = 0;
    };

    // 묶음 하나와 접속자 하나를 자리만으로 셈한 것이다.
    struct Cause {
        bool isSure = false;
        bool isPossible = false;
        bool isBlocked = false;
        bool isBroughtOnly = false;
        bool isBroughtLate = false;
        Facts facts;
    };

    // 의존의 원본마다, 끌어오는지다.
    struct Sources {
        bool sure[Count] = {};
        bool may[Count] = {};
        // 까닭이 없어졌어도 다음 전체 판정까지는 남아 있다. 그동안 더한 의존은 대상을 데려온다.
        bool late[Count] = {};
    };

    static uint32 Ceil(double value) noexcept {
        const auto whole = static_cast<uint32>(value);
        return whole + (whole < value ? 1 : 0);
    }

    uint32 Below(uint32 limit) noexcept {
        return random_.NextUInt32Below(limit);
    }

    NetServerReplication& Server() noexcept {
        return host_.server.replication;
    }

    NetInterest& Interest() noexcept {
        return Server().Interest();
    }

    RpcEvents& ObjectOf(const Item& item) noexcept {
        return host_.server.Get(item.root);
    }

    Vec3d SomePlace() noexcept {
        return {random_.NextDouble01() * Side, random_.NextDouble01() * Side, 0.0};
    }

    uint32 Someone() noexcept {
        const uint32 at = Below(Clients + 2);
        return at < Clients ? at : Nobody;
    }

    uint32 ConnectionOf(uint32 client) const noexcept {
        return client == Nobody ? 0 : guests_[client].connection;
    }

    NetGroupId GroupOf(uint32 group) const noexcept {
        return group == Nobody ? NetGroupId{} : groups_[group];
    }

    NetObjectFilter SomeFilter() noexcept {
        const uint32 at = Below(10);
        return at == 0   ? NetObjectFilter::Always
               : at == 1 ? NetObjectFilter::OwnerOnly
               : at <= 3 ? NetObjectFilter::Custom
                         : NetObjectFilter::Spatial;
    }

    // 가끔 할당 하나를 실패시킨다. 실패하면 앞의 것이 그대로 남으므로 한 번 더 부른다.
    template <typename Fn>
    void Insist(Fn&& call) noexcept {
        if (Below(4) == 0) {
            failing_.FailOnAttempt(1 + Below(3));
        }

        auto done = call();
        failing_.DisableFailure();
        if (!done) {
            CHECK(done.Error() == ErrorCode::OutOfMemory);
            ++seen.shortages;
            auto again = call();
            CHECK(again);
        }
    }

    // ---- 바꾸기 ----

    void Join(uint32 at) noexcept {
        Guest& guest = guests_[at];
        const NetServerReplicationDesc unused{.maxObjects = 256};
        const NetClientReplicationDesc reads{.checksum = checksum_};
        auto rig = UniquePtr<LevelRig>::TryMake(types_.allocator, types_, unused, reads);
        REQUIRE(rig);
        guest.rig = Move(rig.Value());
        auto added = Server().AddConnection(1);
        REQUIRE(added);
        guest.connection = added.Value();
        for (uint32 key = 0; key <= MaxKey; ++key) {
            guest.serials[key] = 0;
            guest.holds[key] = false;
        }

        for (bool& isMember : guest.isMember) {
            isMember = false;
        }

        guest.value = 0;
        guest.hasView = true;
        guest.view = SomePlace();
        guest.pins[0] = Nobody;
        guest.pins[1] = Nobody;
        constexpr double Rates[] = {0.0, 0.0, 64'000.0, 24'000.0};
        guest.rate = static_cast<uint32>(Rates[Below(4)] * tickMs_ / 1'000.0);
        guest.budget = 0;
        for (Flight& flight : guest.flights) {
            flight.isUsed = false;
        }

        guest.nextNumber = 1;
        guest.lastReceived = 0;
        guest.stamps.Clear();
        for (Pair& pair : pairs_[at]) {
            pair = Pair{};
        }

        for (uint64 key = 1; key <= MaxKey; ++key) {
            if (Below(2) == 0) {
                ToggleLoad(guest, key);
            }
        }
    }

    void Rejoin(uint32 at) noexcept {
        Server().RemoveConnection(guests_[at].connection);
        for (Item& item : items_) {
            item.owner = item.owner == at ? Nobody : item.owner;
        }

        ++seen.rejoined;
        Join(at);
    }

    void ToggleLoad(Guest& guest, uint64 key) noexcept {
        if (guest.serials[key] != 0) {
            guest.rig->Unload(guest.serials[key]);
            guest.serials[key] = 0;
        } else {
            guest.serials[key] = guest.rig->Load(key, {.members = LevelMembers});
        }
    }

    void ToggleLevel(uint64 key) noexcept {
        if (host_.FindOpen(key) != nullptr) {
            host_.Shut(key);
        } else if (host_.TryOpen(key, {.members = LevelMembers, .untouched = Below(4)}) !=
                   nullptr) {
            openedMs_[key] = host_.server.nowMs;
            // 그룹에도 막히는 구성원이 하나 있다.
            Insist([&]() noexcept {
                return Server().SetObjectGroup(host_.IdOf(key, LevelMembers - 1), groups_[0]);
            });
        }
    }

    void ToggleFilter(uint32 at) noexcept {
        if (hasFilter_[at]) {
            Server().RemoveFilter(names_[at]);
        } else {
            Insist([&]() noexcept { return Server().AddFilter(names_[at], filters_[at]); });
        }

        hasFilter_[at] = !hasFilter_[at];
        // 새로 등록한 것은 다음 패스에 모두 묻는다.
        for (uint32 number = 0; number < Count; ++number) {
            for (uint32 client = 0; client < Clients && items_[number].name == at; ++client) {
                Restart(pairs_[client][number]);
            }
        }
    }

    // 필터를 바꾼 것은 묶음과 물을 것을 처음부터 다시 정한다. 되돌려도 그렇다.
    static void Forget(Item& item) noexcept {
        item.lastRoot = Nobody;
        item.lastJudge = Nobody;
    }

    // 앞의 답을 이어 셀 수 없다.
    static void Restart(Pair& pair) noexcept {
        pair.sure = 0;
        pair.distant = 0;
        pair.blocked = 0;
        pair.alone = 0;
        pair.wasSettled = false;
    }

    // 이 객체를 다음 패스에 모두에게 묻는다. isNew면 앞의 답을 버린다.
    void AskAll(uint32 at, bool isNew) noexcept {
        for (uint32 client = 0; client < Clients; ++client) {
            Pair& pair = pairs_[client][at];
            pair.isAsked = true;
            pair.isNew = pair.isNew || isNew;
        }
    }

    void Create(Item& item) noexcept {
        const auto at = static_cast<uint32>(&item - items_);
        item = Item{.root = host_.server.Make<RpcEvents>(),
                    .filter = SomeFilter(),
                    .keep = Below(4) == 0,
                    .owner = Someone(),
                    .group = Below(3 * Groups),
                    .name = Below(Filters),
                    .value = Below(3),
                    .hasPlace = Below(8) != 0,
                    .place = SomePlace(),
                    .range = 500.0 + Below(4) * 500.0,
                    .counts = Below(4) != 0,
                    .needsCell = Below(3) == 0,
                    .parent = Below(2) == 0 ? Below(Count) : Nobody};
        item.group = item.group < Groups ? item.group : Nobody;
        for (Item& other : items_) {
            other.brings[at] = false;
        }

        for (uint32 client = 0; client < Clients; ++client) {
            pairs_[client][at] = Pair{};
            for (uint32& pin : guests_[client].pins) {
                pin = pin == at ? Nobody : pin;
            }
        }

        Register(item);
    }

    void Register(Item& item) noexcept {
        const auto call = [&]() noexcept {
            return Server().Register(
                {.root = item.root.Handle(),
                 .filter = item.filter,
                 .required = Below(6) == 0 ? NetRequired::Owner : NetRequired::None,
                 .schedule = {.minInterval = static_cast<uint8>(1 + Below(4))},
                 .keepWhenOutOfScope = item.keep,
                 .owner = ConnectionOf(item.owner),
                 .group = GroupOf(item.group),
                 .custom = {.name = names_[item.name], .data = item.value}},
                host_.server.context);
        };
        if (Below(4) == 0) {
            failing_.FailOnAttempt(1 + Below(4));
        }

        auto made = call();
        failing_.DisableFailure();
        if (!made && made.Error() == ErrorCode::OutOfMemory) {
            ++seen.shortages;
            made = call();
        }

        // 느린 접속자가 앞 객체의 끝을 확인할 때까지 번호가 모자랄 수 있다.
        CHECK((made || made.Error() == ErrorCode::CapacityExceeded));
        item.id = made ? made.Value() : NetObjectId{};
    }

    void Change() noexcept {
        Guest& guest = guests_[Below(Clients)];
        Item& item = items_[Below(Count)];
        const uint32 pick = Below(36);
        if (pick < 10) {
            ChangeGuest(guest, pick);
        } else if (!item.id.IsNull()) {
            ChangeItem(item, pick);
        }

        NoteDoors();
    }

    void ChangeGuest(Guest& guest, uint32 pick) noexcept {
        const auto at = static_cast<uint32>(&guest - guests_);
        switch (pick) {
        case 0:
            guest.view = SomePlace();
            break;
        case 1:
            guest.hasView = Below(4) != 0;
            break;
        case 2: {
            const uint32 group = Below(Groups);
            Insist([&]() noexcept {
                return Server().SetGroupMember(groups_[group], guest.connection,
                                               !guest.isMember[group]);
            });
            guest.isMember[group] = !guest.isMember[group];
            break;
        }
        case 3:
            guest.value = Below(3);
            Server().SetFilterData(guest.connection, guest.value);
            for (Pair& pair : pairs_[at]) {
                pair.isAsked = true;
            }

            break;
        case 4:
            guest.pins[Below(2)] = Below(2) == 0 ? Below(Count) : Nobody;
            break;
        case 5:
        case 6:
            ToggleLoad(guest, 1 + Below(MaxKey));
            break;
        case 7:
            ToggleLevel(1 + Below(MaxKey));
            break;
        case 8:
            if (Below(12) == 0) {
                Rejoin(at);
            }

            break;
        default:
            if (Below(6) == 0) {
                ToggleFilter(Below(Filters));
            } else {
                filters_[Below(Filters)].salt = Below(3);
            }

            break;
        }
    }

    void ChangeItem(Item& item, uint32 pick) noexcept {
        NetServerReplication& server = Server();
        const auto at = static_cast<uint32>(&item - items_);
        switch (pick) {
        case 10:
        case 11:
            item.place = SomePlace();
            item.hasPlace = true;
            item.teleports = Below(2) == 0;
            break;
        case 12:
            item.drift = Vec3d((random_.NextDouble01() - 0.5) * 100.0,
                               (random_.NextDouble01() - 0.5) * 100.0, 0.0);
            break;
        case 13:
            item.drift = Vec3d{};
            break;
        case 14:
        case 15:
            item.parent = Below(Count);
            break;
        case 16:
            item.parent = Nobody;
            break;
        case 17:
        case 18:
            item.owner = Someone();
            CHECK(server.SetOwner(item.id, ConnectionOf(item.owner)));
            break;
        case 19:
            CHECK(server.SetController(item.id, ConnectionOf(Someone())));
            break;
        case 20:
        case 21: {
            const uint32 group = Below(2 * Groups);
            item.group = group < Groups ? group : Nobody;
            Insist([&]() noexcept { return server.SetObjectGroup(item.id, GroupOf(item.group)); });
            break;
        }
        case 22:
        case 23: {
            const NetObjectFilter filter = item.filter;
            const uint32 name = item.name;
            item.filter = SomeFilter();
            item.name = Below(Filters);
            NoteFilter(at, filter, name);
            item.keep = Below(4) == 0;
            Forget(item);
            Insist([&]() noexcept {
                return server.SetFilter(item.id, item.filter, item.keep, names_[item.name]);
            });
            break;
        }
        case 24: {
            const NetObjectFilter filter = item.filter;
            const uint32 name = item.name;
            item.filter = SomeFilter();
            item.name = Below(Filters);
            NoteFilter(at, filter, name);
            item.value = Below(3);
            item.owner = Someone();
            item.group = Below(2) == 0 ? Below(Groups) : Nobody;
            Forget(item);
            Insist([&]() noexcept {
                return server.SetAudience(
                    item.id, {.filter = item.filter,
                              .keepWhenOutOfScope = item.keep,
                              .owner = ConnectionOf(item.owner),
                              .group = GroupOf(item.group),
                              .custom = {.name = names_[item.name], .data = item.value}});
            });
            break;
        }
        case 25:
            item.value = Below(3);
            AskAll(at, false);
            CHECK(server.SetObjectFilterData(item.id, item.value));
            break;
        case 26:
        case 27:
        case 28: {
            const uint32 target = Below(Count);
            if (target == at || items_[target].id.IsNull()) {
                break;
            }

            if (item.brings[target]) {
                Interest().RemoveDependency(item.id.Index(), items_[target].id.Index());
            } else {
                Insist([&]() noexcept {
                    return Interest().TryAddDependency(item.id.Index(), items_[target].id.Index());
                });
            }

            item.brings[target] = !item.brings[target];
            break;
        }
        case 29:
            item.range = 500.0 + Below(4) * 500.0;
            item.counts = Below(4) != 0;
            break;
        case 30:
            item.needsCell = !item.needsCell;
            break;
        case 31:
            CHECK(server.SetSchedule(item.id, {.priority = 0.25f * static_cast<float>(1 + Below(8)),
                                               .minInterval = static_cast<uint8>(1 + Below(4)),
                                               .usesDistance = Below(2) == 0}));
            break;
        case 32:
        case 33:
            if (Below(2) == 0) {
                server.Unregister(item.id);
            } else {
                server.StopReplication(item.id, host_.server.context);
            }

            Create(item);
            break;
        default:
            ObjectOf(item).score = static_cast<int32>(Below(1'000));
            host_.server.Mark(item.root.Handle(), "score");
            break;
        }
    }

    // 종류나 이름이 바뀐 것은 앞의 답을 잇지 않는다.
    void NoteFilter(uint32 at, NetObjectFilter filter, uint32 name) noexcept {
        const bool isNew = items_[at].filter != filter || items_[at].name != name;
        for (uint32 client = 0; client < Clients && isNew; ++client) {
            pairs_[client][at].wasSettled = false;
        }

        if (isNew) {
            AskAll(at, true);
        }
    }

    // 걷는 것이다. 벽에서는 되돌아온다.
    void Wander() noexcept {
        for (Item& item : items_) {
            if (item.id.IsNull()) {
                Register(item);
            }

            item.place += item.drift;
            if (item.place.x < 0.0 || item.place.x > Side || item.place.y < 0.0 ||
                item.place.y > Side) {
                item.drift = -item.drift;
                item.place += item.drift;
            }
        }
    }

    // ---- 부르기 ----

    void CallSome() noexcept {
        Item& item = items_[Below(Count)];
        if (item.id.IsNull() || item.called >= LargeCall - 1) {
            return;
        }

        const uint32 pick = Below(24);
        if (pick < 6) {
            const int32 value = -++item.flashed;
            Call(item, "RpcEvents::Flash", &value);
        } else if (pick == 6) {
            Array<uint8> load(types_.allocator);
            CHECK(load.TryResize(static_cast<usize>(LargeCall + ++item.called)));
            Call(item, "RpcEvents::Load", &load);
        } else {
            const int32 value = ++item.called;
            Call(item, "RpcEvents::Tell", &value);
        }
    }

    void Call(const Item& item, StringView name, const void* argument) noexcept {
        const NetObjectPart* part = Server().PartOf(Server().FindReference(item.root.Handle()));
        REQUIRE(part != nullptr);
        const Span<const NetRpcSchema> rpcs = Server().Table().At(part->schema)->Rpcs();
        uint32 number = 0;
        while (rpcs[number].FullName() != name) {
            ++number;
        }

        const void* const arguments[] = {argument};
        const NetRpcDrop drop =
            Server().Rpcs().Submit(item.root.Handle(), number, arguments, NowNs()).drop;
        CHECK((drop == NetRpcDrop::None || drop == NetRpcDrop::NoRecipient));
    }

    uint64 NowNs() const noexcept {
        return static_cast<uint64>(host_.server.nowMs * 1.0e6);
    }

    // ---- 기대값 ----

    // 기대값이 근거로 삼은 것이다. 엔진의 net.why와 나란히 읽는다.
    void PrintExpected(uint32 at, uint32 client) const noexcept {
        const Guest& guest = guests_[client];
        const Item& item = items_[at];
        if (item.filter == NetObjectFilter::Custom) {
            const Item& judge = items_[JudgeOf(at)];
            const SaltedFilter& filter = filters_[item.name];
            printf("  expected: filter %u exists %d, answers %d for %u and %u at %g, slices %u, "
                   "delays %d (%u passes)\n",
                   item.name, hasFilter_[item.name] ? 1 : 0,
                   filter.Answer(guest.value, judge.value, judge.hasPlace ? judge.place.x : -1.0)
                       ? 1
                       : 0,
                   guest.value, judge.value, judge.hasPlace ? judge.place.x : -1.0, filter.slices,
                   filter.delays ? 1 : 0, filterLeave_);
        }

        if (!IsSpatial(at)) {
            return;
        }

        const uint32 root = RootOf(at);
        const Item& top = items_[root];
        printf("  expected: %g cm from the view (has one: %d), the root has a place: %d, needs a "
               "cell: %d\n",
               DistanceTo(guest, top.place), guest.hasView ? 1 : 0, top.hasPlace ? 1 : 0,
               top.needsCell ? 1 : 0);
        for (uint32 member = 0; member < Count; ++member) {
            const Item& inner = items_[member];
            if (!IsSpatial(member) || RootOf(member) != root) {
                continue;
            }

            const bool hasOffset = member != root && inner.hasPlace && top.hasPlace;
            printf("  expected: member %u (#%u) reaches %g + %g (counts: %d), owner %d, pinned %d",
                   member, inner.id.Index(), inner.range,
                   hasOffset ? Distance(inner.place, top.place) : 0.0, inner.counts ? 1 : 0,
                   static_cast<int32>(inner.owner),
                   guest.pins[0] == member || guest.pins[1] == member ? 1 : 0);
            for (uint32 source = 0; source < Count; ++source) {
                if (!items_[source].id.IsNull() && items_[source].brings[member]) {
                    printf(", brought by %u (#%u, in %d, out %d)", source,
                           items_[source].id.Index(), pairs_[client][source].mustBeIn ? 1 : 0,
                           pairs_[client][source].mustBeOut ? 1 : 0);
                }
            }

            printf("\n");
        }
    }

    // 스스로 뿌리인 것까지 올라간다. 번호가 작은 쪽으로만 붙은 것으로 친다.
    const Item* ParentOf(uint32 at) const noexcept {
        const uint32 parent = items_[at].parent;
        return parent < at && !items_[parent].id.IsNull() ? &items_[parent] : nullptr;
    }

    uint32 RootOf(uint32 at) const noexcept {
        for (const Item* parent = ParentOf(at);
             parent != nullptr && parent->filter == NetObjectFilter::Spatial;
             parent = ParentOf(at)) {
            at = static_cast<uint32>(parent - items_);
        }

        return at;
    }

    // 필터에 물을 때 자리와 값을 내는 것이다(7.26절).
    uint32 JudgeOf(uint32 at) const noexcept {
        for (const Item* parent = ParentOf(at);
             parent != nullptr && parent->filter == NetObjectFilter::Custom &&
             parent->name == items_[at].name && parent->value == items_[at].value;
             parent = ParentOf(at)) {
            at = static_cast<uint32>(parent - items_);
        }

        return at;
    }

    bool IsSpatial(uint32 at) const noexcept {
        return !items_[at].id.IsNull() && items_[at].filter == NetObjectFilter::Spatial;
    }

    bool IsDoorOpen(uint32 at, uint32 client) const noexcept {
        const Item& item = items_[at];
        return (item.group == Nobody || guests_[client].isMember[item.group]) &&
               (item.filter != NetObjectFilter::OwnerOnly || item.owner == client);
    }

    // 문은 바꾸는 자리에서 닫힌다. 패스 사이에 닫혔다 열려도 앞의 객체가 이어지지 않는다.
    void NoteDoors() noexcept {
        for (uint32 client = 0; client < Clients; ++client) {
            for (uint32 at = 0; at < Count; ++at) {
                if (!IsDoorOpen(at, client)) {
                    Break(pairs_[client][at]);
                }

                // 소유하는 순간 들어온다. 패스 사이에 넘겨도 떠남은 그때부터다.
                if (items_[at].owner == client) {
                    pairs_[client][at].distant = 0;
                    pairs_[client][at].isTouched = true;
                }
            }
        }
    }

    static void Break(Pair& pair) noexcept {
        pair.instance = ObjectHandle{};
        pair.nextCall = 0;
    }

    double DistanceTo(const Guest& guest, const Vec3d& place) const noexcept {
        return Distance(guest.view, place);
    }

    // 셀이 모두 있는지와, 확실히 막는지다.
    void JudgeCells(const Item& root, const Guest& guest, bool& hasAll,
                    bool& isBlocked) const noexcept {
        hasAll = true;
        isBlocked = false;
        if (!root.needsCell || !root.hasPlace) {
            return;
        }

        for (uint64 key = 1; key <= MaxKey; ++key) {
            if (isOpen_[key] && IsOver(key, root.place) && !guest.holds[key]) {
                hasAll = false;
                // 새로 올린 셀은 한동안 기다려 준다.
                isBlocked = isBlocked ||
                            host_.server.nowMs + tickMs_ - openedMs_[key] > CellWaitMs + tickMs_;
            }
        }
    }

    // 레벨 key의 바닥이다. 겹치는 자리도, 아무것도 없는 자리도 있다.
    static bool IsOver(uint64 key, const Vec3d& place) noexcept {
        const double from = static_cast<double>(key - 1) * 1'500.0;
        return place.x >= from && place.x <= from + 2'200.0;
    }

    Cause JudgeGroup(uint32 root, uint32 client, const Sources& sources) const noexcept {
        const Guest& guest = guests_[client];
        const Item& top = items_[root];
        double reach = 0.0;
        double farthest = 0.0;
        bool isHeld = false;
        bool isBrought = false;
        bool mayBeBrought = false;
        bool isBroughtLate = false;
        Cause cause;
        Facts& facts = cause.facts;
        for (uint32 at = 0; at < Count; ++at) {
            const Item& item = items_[at];
            if (!IsSpatial(at) || RootOf(at) != root) {
                continue;
            }

            if (at == root || item.counts) {
                const double offset = at != root && item.hasPlace && top.hasPlace
                                          ? Distance(item.place, top.place)
                                          : 0.0;
                reach = math::Max(reach, item.range + offset);
                // 뿌리까지의 거리는 100 cm로 올림한다(7.15절). 그만큼은 어느 쪽도 아니다.
                farthest = math::Max(farthest, item.range + Ceil(offset / 100.0) * 100.0);
            }

            facts.isPinned = facts.isPinned || guest.pins[0] == at || guest.pins[1] == at;
            isHeld = isHeld || item.owner == client || facts.isPinned;
            for (uint32 source = 0; source < Count; ++source) {
                facts.mayBeBrought = facts.mayBeBrought ||
                                     (!items_[source].id.IsNull() && items_[source].brings[at] &&
                                      (sources.may[source] || sources.late[source]));
            }

            // 대상도 자기 문을 지나야 묶음을 데려온다(7.20절).
            for (uint32 source = 0; source < Count && IsDoorOpen(at, client); ++source) {
                if (!items_[source].id.IsNull() && items_[source].brings[at]) {
                    isBrought = isBrought || sources.sure[source];
                    mayBeBrought = mayBeBrought || sources.may[source];
                    isBroughtLate = isBroughtLate || sources.late[source];
                }
            }
        }

        // 셈의 끝자리만큼은 어느 쪽도 아니다.
        const double distance = DistanceTo(guest, top.place);
        const bool isInside =
            !top.hasPlace || (guest.hasView && distance < reach * (1.0 - 1.0e-6) - 0.01);
        const bool isOutside =
            top.hasPlace && (!guest.hasView || distance > farthest * 1.1 * (1.0 + 1.0e-6) + 0.01);
        bool hasCells = true;
        JudgeCells(top, guest, hasCells, cause.isBlocked);
        facts.isHeld = isHeld;
        facts.isInside = isInside;
        facts.isKeptInside =
            !top.hasPlace || (guest.hasView && distance < reach * 1.1 * (1.0 - 1.0e-6) - 0.01);
        facts.isOutside = isOutside;
        facts.isBeyond =
            top.hasPlace && (!guest.hasView || distance > farthest * (1.0 + 1.0e-6) + 0.01);
        facts.hasCells = hasCells;
        facts.isBlocked = cause.isBlocked && !isHeld;
        facts.isBrought = isBrought;
        cause.isBlocked = cause.isBlocked && !isHeld;
        cause.isSure = isHeld || (hasCells && (isInside || isBrought));
        cause.isPossible = isHeld || !isOutside || mayBeBrought;
        cause.isBroughtOnly = cause.isSure && !isHeld && !isInside;
        cause.isBroughtLate = isBroughtLate;
        return cause;
    }

    struct Verdict {
        bool isSure = false;
        bool isPossible = false;
        bool isBlocked = false;
        bool isBroughtOnly = false;
        bool mustBeIn = false;
        bool mustBeOut = false;
        bool mayBring = false; // 의존한 것을 끌어올 수 있다
        bool isBroughtLate = false;
        bool isLate = false; // Sources::late
        bool mustStay = false;
        bool mustWait = false;
    };

    // 떠남 지연이 아직 남았는가. 지금 까닭이 없어진 것이면 이번 패스부터 센다.
    bool IsInDelay(const Pair& pair, uint32 delayMs) const noexcept {
        const double nowMs = host_.server.nowMs + tickMs_;
        const double lostAtMs = pair.sure != 0 ? nowMs : pair.lostAtMs;
        return pair.wasSettled && nowMs - lostAtMs + 1.0 < delayMs;
    }

    Verdict JudgeItem(uint32 at, uint32 client, const Cause& cause) const noexcept {
        const Item& item = items_[at];
        const Pair& pair = pairs_[client][at];
        const bool isOpen = IsDoorOpen(at, client);
        const bool isOwned = item.owner == client;
        Verdict verdict;
        if (item.filter == NetObjectFilter::Spatial) {
            verdict = {cause.isSure, cause.isPossible, cause.isBlocked, cause.isBroughtOnly};
            const uint32 blocked = cause.isBlocked ? pair.blocked + 1 : 0;
            verdict.mayBring = cause.isPossible;
            verdict.isBroughtLate = cause.isBroughtLate;
            verdict.isLate = cause.isPossible || cause.isBroughtLate || pair.distant + 1 < full_;
            verdict.mustBeIn = isOwned || (cause.isSure && pair.sure + 1 >= full_);
            verdict.mustBeOut =
                !isOwned && ((!cause.isPossible && pair.distant + 1 >= leave_ &&
                              !cause.isBroughtLate && pair.alone + 1 >= leave_) ||
                             blocked >= full_ || (cause.isBlocked && guests_[client].hasLostCell));
            const Facts& facts = cause.facts;
            const bool isSteady = pair.wasOpen && isOpen && !item.hasJoined && !pair.isTouched;
            verdict.mustStay = isSteady && pair.has && facts.hasCells &&
                               (facts.isKeptInside || IsInDelay(pair, delayMs_));
            // 셀이 없으면 새것은 들지 않는다. 새로 올린 셀을 기다려 주는 것은 받던 것뿐이다.
            verdict.mustWait = isSteady && !pair.has && !facts.isHeld &&
                               (!facts.hasCells || (facts.isBeyond && !facts.mayBeBrought));
        } else if (item.filter == NetObjectFilter::Custom) {
            const Item& judge = items_[JudgeOf(at)];
            const SaltedFilter& filter = filters_[item.name];
            const bool isAllowed =
                hasFilter_[item.name] && filter.Answer(guests_[client].value, judge.value,
                                                       judge.hasPlace ? judge.place.x : -1.0);
            const uint32 delay = filter.delays && !pair.isNew ? filterLeave_ : 0;
            const uint32 slices = pair.isAsked || pair.isNew ? 1 : filter.slices;
            verdict = {isAllowed, isAllowed};
            const bool isSteady = pair.wasOpen && isOpen && !pair.isTouched && !pair.isNew;
            verdict.mustStay = isSteady && pair.has && hasFilter_[item.name] && filter.delays &&
                               IsInDelay(pair, delayMs_);
            verdict.mustWait = isSteady && !pair.has && !isOwned && !isAllowed;
            // 답이 바뀐 것은 차례가 와야 안다. 떠나는 중에는 끌어오지 못한다(7.27절).
            verdict.mayBring =
                isOwned || (hasFilter_[item.name] && (isAllowed || pair.distant + 1 < slices));
            verdict.mustBeIn = isOwned || (isAllowed && pair.sure + 1 >= slices);
            verdict.mustBeOut = !isOwned && (!hasFilter_[item.name] ||
                                             (!isAllowed && pair.distant + 1 >= slices + delay));
        } else {
            verdict = {true, true, false, false, true, false, true};
        }

        verdict.mustBeIn = verdict.mustBeIn && isOpen;
        verdict.mustBeOut = verdict.mustBeOut || !isOpen;
        verdict.mayBring = verdict.mayBring && isOpen;
        verdict.isLate = (verdict.isLate || verdict.mayBring) && isOpen;
        return verdict;
    }

    // 이번 패스에 있어야 하는 것과 없어야 하는 것을 정한다. 의존은 스스로 까닭이 있는 원본에서
    // 넓혀 간다. 서로를 끌어오는 것끼리는 까닭이 되지 않는다(7.17절). 있어야 하는 쪽은 원본이 앞
    // 패스에도 있어야 했을 때만 친다. 사슬 하나에 한 패스씩 늦어도 된다.
    void Expect() noexcept {
        for (uint32 client = 0; client < Clients; ++client) {
            Sources sources;
            Verdict verdicts[Count];
            Cause causes[Count];
            for (bool isDone = false; !isDone;) {
                isDone = true;
                for (uint32 at = 0; at < Count; ++at) {
                    if (items_[at].id.IsNull()) {
                        continue;
                    }

                    causes[at] = IsSpatial(at) ? JudgeGroup(RootOf(at), client, sources) : Cause{};
                    verdicts[at] = JudgeItem(at, client, causes[at]);
                    const bool isSure = verdicts[at].mustBeIn && pairs_[client][at].mustBeIn;
                    if (isSure != sources.sure[at] || verdicts[at].mayBring != sources.may[at] ||
                        verdicts[at].isLate != sources.late[at]) {
                        sources.sure[at] = isSure;
                        sources.may[at] = verdicts[at].mayBring;
                        sources.late[at] = verdicts[at].isLate;
                        isDone = false;
                    }
                }
            }

            for (uint32 at = 0; at < Count; ++at) {
                Pair& pair = pairs_[client][at];
                const Verdict& verdict = verdicts[at];
                const uint32 turn = items_[at].filter == NetObjectFilter::Custom && !pair.isAsked
                                        ? filters_[items_[at].name].slices
                                        : full_;
                if (verdict.isSure) {
                    pair.wasSettled = pair.sure + 1 >= turn;
                } else if (pair.sure != 0) {
                    pair.lostAtMs = host_.server.nowMs + tickMs_;
                }

                seen.asks += (pair.isAsked || pair.isNew) && verdict.mustBeOut ? 1 : 0;
                pair.isAsked = false;
                pair.isNew = false;
                pair.isTouched = false;
                pair.mustStay = verdict.mustStay;
                pair.mustWait = verdict.mustWait;
                pair.facts = causes[at].facts;
                pair.isShutBrought = false;
                for (uint32 source = 0; source < Count; ++source) {
                    pair.isShutBrought = pair.isShutBrought ||
                                         (!items_[source].id.IsNull() && !IsDoorOpen(at, client) &&
                                          items_[source].brings[at] && sources.sure[source]);
                }

                pair.sure = verdict.isSure ? pair.sure + 1 : 0;
                pair.distant = verdict.isPossible ? 0 : pair.distant + 1;
                pair.blocked = verdict.isBlocked ? pair.blocked + 1 : 0;
                pair.alone = verdict.isBroughtLate ? 0 : pair.alone + 1;
                pair.mustBeIn = verdict.mustBeIn;
                pair.mustBeOut = verdict.mustBeOut;
                seen.hidden += verdict.isBlocked && verdict.isPossible && verdict.mustBeOut ? 1 : 0;
                seen.brought += verdict.isBroughtOnly && verdict.mustBeIn ? 1 : 0;
                seen.shut += !items_[at].id.IsNull() && !IsDoorOpen(at, client) ? 1 : 0;
            }
        }
    }

    // ---- 한 패스 ----

    // NetGame이 패스마다 하는 일이다: 묶음, 자리, 시점, 셀을 넣는다.
    void Follow() noexcept {
        NetInterest& interest = Interest();
        interest.VisitUngrouped([](uint32) noexcept {});
        bool hasJoined[Count] = {}; // 뿌리마다, 새로 든 것이 있는지다
        for (uint32 at = 0; at < Count; ++at) {
            Item& item = items_[at];
            const uint32 index = item.id.Index();
            if (item.id.IsNull() || item.filter != NetObjectFilter::Spatial) {
                item.lastRoot = Nobody;
                continue;
            }

            interest.SetRange(index, item.range, item.counts);
            interest.SetRequiresCell(index, item.needsCell);
            const uint32 root = RootOf(at);
            hasJoined[root] = hasJoined[root] || item.lastRoot != root;
            interest.SetRoot(index, items_[root].id.Index());
            const Vec3d offset = item.place - items_[root].place;
            if (root != at && (item.lastRoot != root || item.lastOffset != offset)) {
                interest.NoteMemberMoved(index);
            }

            item.lastRoot = root;
            item.lastOffset = offset;
        }

        // 가깝던 것이 들면 묶음 전체가 가까워지고, 떠남은 그때부터다(7.15절의 표).
        for (uint32 at = 0; at < Count; ++at) {
            items_[at].hasJoined = IsSpatial(at) && hasJoined[RootOf(at)];
            for (uint32 client = 0; IsSpatial(at) && hasJoined[RootOf(at)] && client < Clients;
                 ++client) {
                pairs_[client][at].distant = 0;
            }
        }

        interest.VisitNewRoots([](uint32) noexcept {});
        for (uint32 at = 0; at < Count; ++at) {
            Item& item = items_[at];
            if (IsSpatial(at) && item.hasPlace) {
                CHECK(interest.SetPlace(item.id.Index(), item.place, item.teleports));
            }

            item.teleports = false;
        }

        interest.VisitStale([&](uint32 member, uint32 root) noexcept {
            const Item& inner = ItemAt(member);
            const Item& outer = ItemAt(root);
            interest.SetOffset(member, inner.hasPlace && outer.hasPlace
                                           ? Distance(inner.place, outer.place)
                                           : 0.0);
        });
        FollowFilters();
        for (const Guest& guest : guests_) {
            const Vec3d views[] = {guest.view};
            interest.SetViews(guest.connection, Span<const Vec3d>(views, guest.hasView ? 1 : 0));
            uint32 pins[2] = {};
            NetObjectId targets[2] = {};
            for (uint32 number = 0; number < 2; ++number) {
                targets[number] =
                    guest.pins[number] != Nobody ? items_[guest.pins[number]].id : NetObjectId{};
                pins[number] = targets[number].IsNull() ? 0 : targets[number].Index();
            }

            interest.SetPins(guest.connection, pins);
            Server().SetViewTargets(guest.connection, targets);
        }

        Server().VisitStaleCells([&](uint32 root) noexcept {
            NetServerLevelId found[MaxKey];
            uint32 count = 0;
            for (uint64 key = 1; key <= MaxKey; ++key) {
                if (isOpen_[key] && IsOver(key, interest.PlaceOf(root))) {
                    found[count++] = Server().Levels().Find(LevelRig::KeyOf(key));
                }
            }

            Insist([&]() noexcept {
                return Server().SetCells(root, Span<const NetServerLevelId>(found, count));
            });
        });
    }

    const Item& ItemAt(uint32 index) const noexcept {
        const Item* found = &items_[0];
        for (const Item& item : items_) {
            found = !item.id.IsNull() && item.id.Index() == index ? &item : found;
        }

        CHECK(found->id.Index() == index);
        return *found;
    }

    void FollowFilters() noexcept {
        for (uint32 at = 0; at < Count; ++at) {
            Item& item = items_[at];
            if (item.id.IsNull() || item.filter != NetObjectFilter::Custom) {
                item.lastJudge = Nobody;
                continue;
            }

            const Item* parent = ParentOf(at);
            (void)Server().FollowJudgement(item.id, parent != nullptr ? parent->id : NetObjectId{});
            const uint32 judge = JudgeOf(at);
            for (uint32 client = 0; client < Clients && item.lastJudge != judge; ++client) {
                Restart(pairs_[client][at]);
            }

            item.lastJudge = judge;
        }

        for (const Item& item : items_) {
            if (!item.id.IsNull() && item.filter == NetObjectFilter::Custom) {
                Server().NotePlace(item.id, item.hasPlace ? &item.place : nullptr, false);
            }
        }
    }

    void NoteCells() noexcept {
        for (uint64 key = 1; key <= MaxKey; ++key) {
            isOpen_[key] = host_.FindOpen(key) != nullptr;
        }

        for (Guest& guest : guests_) {
            guest.hasLostCell = false;
            for (uint64 key = 1; key <= MaxKey; ++key) {
                const NetLevelLink link =
                    Server().Levels().LinkOf(guest.connection, LevelRig::KeyOf(key));
                const bool holds = link != NetLevelLink::None && link != NetLevelLink::Closing;
                guest.hasLostCell =
                    guest.hasLostCell || (guest.holds[key] && !holds && isOpen_[key]);
                guest.holds[key] = holds;
            }
        }
    }

    bool Pass(bool isRough) noexcept {
        ++now_;
        for (Guest& guest : guests_) {
            Hear(guest, isRough);
        }

        NoteCells();
        Follow();
        Expect();
        if (isRough && Below(8) == 0) {
            failing_.FailOnAttempt(1 + Below(8));
        }

        ServerSide& server = host_.server;
        const auto passed = Server().BeginPass(++server.tick, server.context, server.judges);
        failing_.DisableFailure();
        CHECK((passed || passed.Error() == ErrorCode::OutOfMemory));
        seen.shortages += passed ? 0 : 1;
        seen.sharedFields += Server().LastCapture().shared;
        seen.keptFields += Server().LastCapture().fields - Server().LastCapture().shared;
        seen.manyJobs += Server().LastCapture().jobs > 1 ? 1 : 0;
        seen.manyBatches += Server().LastCapture().batches > 1 ? 1 : 0;
        server.Judge();
        Server().Rpcs().BeginPass(NowNs());
        if (!IsScopeRight()) {
            return false;
        }

        if (jobs_ != nullptr) {
            SendTogether(isRough);
            Server().AdvanceTraffic(NowNs());
        }

        for (uint32 client = 0; client < Clients; ++client) {
            Guest& guest = guests_[client];
            if (jobs_ == nullptr) {
                Speak(guest, isRough);
                Fill(guest, [&](TestPacket& packet) noexcept {
                    WritePacket(host_.server, guest.connection, packet, LinePacketBytes);
                });
                failing_.DisableFailure();
                Launch(guest, isRough);
            }

            Receive(guest, isRough);
            if (!IsHeardRight(client)) {
                return false;
            }
        }

        // 순번이 오르지 않은 두 번째 송신이다. 그 사이에 결말이 와서 보낼 것이 달라졌다.
        if (jobs_ != nullptr && Below(3) == 0) {
            SendTogether(isRough);
        }

        return true;
    }

    // ---- 회선 ----

    void Hear(Guest& guest, bool isRough) noexcept {
        LevelRig& rig = *guest.rig;
        rig.Report();
        if (isRough && Below(3) == 0) {
            return;
        }

        while (rig.up.Count() != 0) {
            CHECK(Server().Levels().ReadReport(guest.connection, rig.up.Front(),
                                               &host_.server.stats) == NetFrameOutcome::Accepted);
            rig.up.Pop();
        }
    }

    // NetServerHost의 송신 하나다. 메시지를 모두 보낸 뒤 연결마다의 패킷을 작업으로 쓴다.
    void SendTogether(bool isRough) noexcept {
        for (Guest& guest : guests_) {
            Speak(guest, isRough);
            failing_.DisableFailure();
        }

        CHECK(Server().TryReserveWriters(jobs_->WorkerCount()));
        const uint64 allocations = failing_.Attempts();
        jobs_->Run(Clients, [&](usize at, uint32 worker) noexcept {
            Guest& guest = guests_[at];
            Fill(guest, [&](TestPacket& packet) noexcept {
                WritePacketAs(host_.server, worker, guest.connection, packet, LinePacketBytes);
            });
        });
        // 필드마다의 기록만 작업 안에서 는다.
        CHECK((measuresFields_ || failing_.Attempts() == allocations));
        Server().FinishWrites(&host_.server.stats);
        for (Guest& guest : guests_) {
            Launch(guest, isRough);
        }
    }

    // 신뢰 메시지를 보낸다. 이때 켠 할당 실패는 부른 쪽이 끈다.
    void Speak(Guest& guest, bool isRough) noexcept {
        LevelRig& rig = *guest.rig;
        rig.down.room.now =
            isRough && Below(3) == 0 ? Below(4'000) : usize{NetMaxReliableMessageBytes};
        if (isRough && Below(8) == 0) {
            failing_.FailOnAttempt(1 + Below(8));
        }

        Server().Levels().SendMessages(guest.connection, rig.down, &host_.server.stats);
        Server().SendLarge(guest.connection, rig.down, host_.server.context);
        while (guest.stamps.Size() < rig.down.Count()) {
            CHECK(guest.stamps.TryPushBack(guest.nextNumber++));
            ++seen.large;
        }
    }

    // 이번 패스의 패킷을 write(packet)으로 쓴다. 작업 안에서도 부르므로 이 접속자의 것만 고친다.
    template <class Write>
    void Fill(Guest& guest, Write&& write) noexcept {
        // 큰 패킷 하나만큼까지 모인다(NetSendLineTestSupport.cpp).
        constexpr int64 Header = 64;
        constexpr auto Most = static_cast<int64>(LinePacketBytes) + Header;
        guest.budget = math::Min(guest.budget + guest.rate, Most);
        for (Flight& flight : guest.flights) {
            if (flight.isUsed || (guest.rate != 0 && guest.budget <= 0)) {
                continue;
            }

            write(flight.packet);
            guest.budget -= static_cast<int64>(flight.packet.bytes) + Header;
            if (flight.packet.bytes == 0) {
                break;
            }

            flight.isUsed = true;
            flight.isNew = true;
            if (!flight.packet.more) {
                break;
            }
        }
    }

    // 쓴 차례로 번호와 도착할 때를 정한다.
    void Launch(Guest& guest, bool isRough) noexcept {
        for (Flight& flight : guest.flights) {
            if (!flight.isNew) {
                continue;
            }

            flight.isNew = false;
            Digest(flight.packet.Body());
            flight.packet.number = guest.nextNumber++;
            flight.isHandled = false;
            flight.isReceived = false;
            flight.isLost = isRough && Below(6) == 0;
            flight.arrivesAt = now_ + (isRough ? Below(4) : 0);
            flight.resolvesAt = flight.arrivesAt + (isRough ? Below(4) : 0);
        }
    }

    void Digest(Span<const uint8> bytes) noexcept {
        digest = digest * 31 +
                 Fnv1a64(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    }

    // 번호가 늘어나는 차례로만 처리한다. 늦은 것은 버린다(3.4절).
    void Receive(Guest& guest, bool isRough) noexcept {
        LevelRig& rig = *guest.rig;
        while (Flight* flight = NextArrived(guest)) {
            flight->isHandled = true;
            if (flight->isLost || flight->packet.number < guest.lastReceived) {
                ++seen.lost;
                continue;
            }

            guest.lastReceived = flight->packet.number;
            CHECK(ReadPacket(rig.client, flight->packet.Body()) == ErrorCode::None);
            flight->isReceived = true;
        }

        while (rig.down.Count() != 0 && (!isRough || Below(3) == 0)) {
            // 먼저 보낸 패킷은 이제 늦은 것이다.
            guest.lastReceived = math::Max(guest.lastReceived, guest.stamps[0]);
            Digest(rig.down.Front());
            CHECK(rig.down.DeliverNext(host_.server, rig.client, guest.connection));
            CHECK(guest.stamps.TryRemoveAt(0));
        }

        while (Flight* flight = NextResolved(guest)) {
            Resolve(host_.server, guest.connection, flight->packet, flight->isReceived);
            flight->isUsed = false;
        }

        (void)rig.client.replication.ApplyPending(rig.client.context, 0);
        for (uint32 serial = rig.client.replication.Levels().TakeReload(); serial != 0;
             serial = rig.client.replication.Levels().TakeReload()) {
            for (uint64 key = 1; key <= MaxKey; ++key) {
                if (guest.serials[key] == serial) {
                    ToggleLoad(guest, key);
                    ToggleLoad(guest, key);
                }
            }
        }
    }

    Flight* NextArrived(Guest& guest) noexcept {
        Flight* next = nullptr;
        for (Flight& flight : guest.flights) {
            if (flight.isUsed && !flight.isHandled && flight.arrivesAt <= now_ &&
                (next == nullptr || flight.packet.number < next->packet.number)) {
                next = &flight;
            }
        }

        return next;
    }

    Flight* NextResolved(Guest& guest) noexcept {
        Flight* next = nullptr;
        for (Flight& flight : guest.flights) {
            if (flight.isUsed && flight.isHandled && flight.resolvesAt <= now_ &&
                (next == nullptr || flight.packet.number < next->packet.number)) {
                next = &flight;
            }
        }

        return next;
    }

    // ---- 견주기 ----

    bool Has(uint32 at, uint32 client) noexcept {
        const NetRecordState state =
            Server().RecordState(guests_[client].connection, items_[at].id);
        return state == NetRecordState::Creating || state == NetRecordState::Present;
    }

    bool Fail(const char* what, uint32 at, uint32 client) noexcept {
        const Item& item = items_[at];
        const Pair& pair = pairs_[client][at];
        printf("  %s: item %u (#%u, filter %u, owner %d, group %d, root %u), client %u\n", what, at,
               item.id.Index(), static_cast<uint32>(item.filter), static_cast<int32>(item.owner),
               static_cast<int32>(item.group), RootOf(at), client);
        printf("  sure %u, distant %u, blocked %u of %u and %u passes; pass %u, %g ms\n", pair.sure,
               pair.distant, pair.blocked, full_, leave_, now_, tickMs_);
        PrintExpected(at, client);
        WhyReader why(types_, Server());
        const StringView text = why.Why(item.id, guests_[client].connection);
        printf("%.*s", static_cast<int>(text.ByteCount()), text.Data());
        return false;
    }

    bool IsScopeRight() noexcept {
        for (uint32 client = 0; client < Clients; ++client) {
            for (uint32 at = 0; at < Count; ++at) {
                if (!items_[at].id.IsNull() && !IsPairRight(at, client)) {
                    return false;
                }
            }

            for (const UniquePtr<ServerLevel>& level : host_.levels) {
                for (uint32 member = 0; member < level->members.Size(); ++member) {
                    if (!IsMemberRight(*level, member, client)) {
                        return false;
                    }
                }
            }

            CHECK(Server().Rpcs().FailureOf(guests_[client].connection) ==
                  NetRpcOutboxFailure::None);
            CHECK(Server().ArePagesRight(guests_[client].connection));
        }

        return IsBalanced();
    }

    // 레벨에 놓인 것은 그룹과 레벨에만 막힌다.
    bool IsMemberRight(const ServerLevel& level, uint32 member, uint32 client) noexcept {
        const Guest& guest = guests_[client];
        const NetObjectId id = Server().Find(level.members[member].Root());
        const bool isInGroup = member + 1 != LevelMembers || guest.isMember[0];
        const NetRecordState state = Server().RecordState(guest.connection, id);
        const bool isReceiving =
            state == NetRecordState::Creating || state == NetRecordState::Present;
        const bool isOpen = Server().Levels().LinkOf(
                                guest.connection, LevelRig::KeyOf(level.key)) == NetLevelLink::Open;
        bool isRight = Server().MatchesScope(guest.connection, id) && (isInGroup || !isReceiving);
        if (isRight && (!asks_ || (now_ + member + client) % 7 != 0)) {
            return true;
        }

        ++seen.levels;
        WhyReader why(types_, Server());
        const StringView text = why.Why(id, guest.connection);
        const StringView verdict = VerdictOf(text);
        isRight = isRight && verdict.StartsWith(isInGroup ? "in scope: " : "out of scope: ") &&
                  verdict.Contains("not in group \"One\"") == !isInGroup &&
                  verdict.Contains("its level is not open there") ==
                      (state == NetRecordState::None && !isOpen) &&
                  verdict.Contains("its number ") == (state == NetRecordState::Binding ||
                                                      (state == NetRecordState::None && isOpen));
        if (!isRight) {
            printf("  member %u of level %u is wrong for client %u: state %u, open %d\n%.*s",
                   member, static_cast<uint32>(level.key), client, static_cast<uint32>(state),
                   isOpen ? 1 : 0, static_cast<int>(text.ByteCount()), text.Data());
        }

        return isRight;
    }

    // "  => " 줄이다. 연결을 정한 글에 하나뿐이다.
    static StringView VerdictOf(StringView text) noexcept {
        constexpr StringView Mark = "  => ";
        const usize start = text.Find(Mark);
        if (start == IndexNone) {
            return {};
        }

        const usize from = start + Mark.ByteCount();
        const StringView rest = text.SliceBytes(from, text.ByteCount() - from);
        const usize end = rest.Find("\n");
        return end == IndexNone ? rest : rest.SliceBytes(0, end);
    }

    // 바꾸고 아직 판정하지 않은 때다. 범위는 레코드와 맞고, 까닭 없는 결론이 없다.
    bool AskBetween() noexcept {
        WhyReader why(types_, Server());
        for (uint32 at = 0; at < Count; ++at) {
            const Item& item = items_[at];
            if (item.id.IsNull()) {
                continue;
            }

            const StringView all = why.Why(item.id, 0);
            if (all.Contains("BUG") || all.Contains("scope: \n")) {
                return Fail("net.why without a connection is wrong", at, 0);
            }

            const uint32 client = (now_ + at) % Clients;
            const StringView one = VerdictOf(why.Why(item.id, guests_[client].connection));
            if (one.Contains("BUG") || one.EndsWith("scope: ") ||
                !one.StartsWith(Has(at, client) ? "in scope: " : "out of scope: ")) {
                return Fail("net.why between passes is wrong", at, client);
            }

            StringBuilder<> object(types_.allocator);
            CHECK(Server().DescribeObject(item.id, {.connection = guests_[client].connection},
                                          host_.server.context, object));
        }

        for (const Guest& guest : guests_) {
            CHECK(!why.Scope(guest.connection).Contains("BUG"));
        }

        CHECK(!why.Grid().IsEmpty());
        CHECK(!why.Filters().IsEmpty());
        return true;
    }

    bool IsPairRight(uint32 at, uint32 client) noexcept {
        const Item& item = items_[at];
        Pair& pair = pairs_[client][at];
        const uint32 connection = guests_[client].connection;
        const bool has = Has(at, client);
        if (pair.mustBeIn && !has) {
            return Fail("it is missing", at, client);
        }

        if (pair.mustBeOut && has) {
            return Fail(IsDoorOpen(at, client) ? "it stays" : "it leaks", at, client);
        }

        if (pair.mustStay && !has) {
            return Fail("it left too early", at, client);
        }

        if (pair.mustWait && has) {
            return Fail("it came without a reason", at, client);
        }

        seen.stays += pair.mustStay && !pair.mustBeIn ? 1 : 0;
        seen.stops += pair.mustWait && !pair.mustBeOut ? 1 : 0;
        pair.has = has;
        pair.wasOpen = IsDoorOpen(at, client);

        const NetRecordState state = Server().RecordState(connection, item.id);
        if (!Server().MatchesScope(connection, item.id) || state == NetRecordState::Binding ||
            (state == NetRecordState::Paused && !item.keep)) {
            return Fail("its record does not match", at, client);
        }

        seen.in += pair.mustBeIn ? 1 : 0;
        seen.out += pair.mustBeOut ? 1 : 0;
        for (uint32 parent = 0; parent < Count; ++parent) {
            if (has && Server().IsSeenWith(item.id, items_[parent].id)) {
                ++seen.together;
                if (!Has(parent, client)) {
                    printf("  parent %u\n", parent);
                    return Fail("its parent is missing", at, client);
                }
            }
        }

        if (!pair.mustBeIn) {
            Break(pair);
        } else if (pair.nextCall == 0) {
            pair.nextCall = item.called + 1;
        }

        // 부르는 값이 비싸 돌아가며 묻는다.
        return !asks_ || (now_ + at + client * 5) % 11 != 0 || IsWhyRight(at, client, has);
    }

    bool IsWhyRight(uint32 at, uint32 client, bool has) noexcept {
        ++seen.whys;
        WhyReader why(types_, Server());
        const StringView verdict = VerdictOf(why.Why(items_[at].id, guests_[client].connection));
        const bool isTold =
            verdict.StartsWith(has ? "in scope: " : "out of scope: ") &&
            !verdict.EndsWith("scope: ") && !verdict.Contains("BUG") &&
            (has ? IsReasonRight(verdict, at, client) : AreBlocksRight(verdict, at, client));
        return isTold || Fail("net.why is wrong", at, client);
    }

    bool IsReasonRight(StringView verdict, uint32 at, uint32 client) const noexcept {
        const Item& item = items_[at];
        if (item.filter == NetObjectFilter::Always) {
            return verdict.Contains(item.group == Nobody ? "every connection receives it"
                                                         : "every member of group \"");
        }

        if (item.owner == client) {
            return verdict == "in scope: owned";
        }

        const Facts& facts = pairs_[client][at].facts;
        return !facts.isPinned || item.filter != NetObjectFilter::Spatial ||
               verdict.Contains("pinned as #");
    }

    // 막는 것은 모두 적고 막지 않는 것은 적지 않는다. 어느 쪽인지 셈으로 알 수 없는 것은 넘긴다.
    bool AreBlocksRight(StringView verdict, uint32 at, uint32 client) noexcept {
        ++seen.blocks;
        const Item& item = items_[at];
        const Pair& pair = pairs_[client][at];
        const Facts& facts = pair.facts;
        const bool isOwned = item.owner == client;
        const bool isShut = item.group != Nobody && !guests_[client].isMember[item.group];
        const bool isCustom = item.filter == NetObjectFilter::Custom && !isOwned;
        const bool isSpatial = item.filter == NetObjectFilter::Spatial && !isOwned;
        const auto agrees = [verdict](StringView text, bool isSure, bool isPossible) noexcept {
            return verdict.Contains(text) ? isPossible : !isSure;
        };
        const auto is = [&agrees](StringView text, bool isTrue) noexcept {
            return agrees(text, isTrue, isTrue);
        };
        const bool hasFilter = hasFilter_[item.name];
        const uint32 longest = filters_[item.name].slices + filterLeave_;
        const bool isFar = isSpatial && !facts.isHeld && !facts.isInside && !facts.isBrought &&
                           !pair.isShutBrought;
        const bool isSurelyFar = isFar && !facts.mayBeBrought &&
                                 (facts.isOutside || (facts.isBeyond && IsDoorOpen(at, client)));
        return is("not in group \"", isShut) &&
               is("owner only", item.filter == NetObjectFilter::OwnerOnly && !isOwned) &&
               is("no filter is registered as ", isCustom && !hasFilter) &&
               agrees("refused by filter ", isCustom && hasFilter && pair.distant >= longest,
                      isCustom && hasFilter && pair.sure < longest) &&
               !verdict.Contains("has not been asked") &&
               !verdict.Contains("waits for its place") && agrees("too far", isSurelyFar, isFar) &&
               agrees("cell \"", isSpatial && facts.isBlocked,
                      isSpatial && !facts.isHeld && !facts.hasCells) &&
               !(isShut && verdict.Contains("it comes in at"));
    }

    bool IsBalanced() noexcept {
        const NetStatBlock& stats = host_.server.stats;
        uint64 ended = stats.Total(StatRpcConfirmed) + stats.Total(StatRpcUnreliableSent);
        for (uint32 why = 0; why <= static_cast<uint32>(NetRpcDrop::WorldEnded); ++why) {
            const NetStat* drops = FindRpcDropStat(NetRpcStage::Send, static_cast<NetRpcDrop>(why));
            ended += drops != nullptr ? stats.Total(*drops) : 0;
        }

        for (const Guest& guest : guests_) {
            ended += Server().Rpcs().PendingCalls(guest.connection);
        }

        if (stats.Total(StatRpcEnqueued) != ended || !SendsAgree(Server().RpcMeter(), stats)) {
            printf("  %llu calls entered the streams and %llu are known\n",
                   static_cast<unsigned long long>(stats.Total(StatRpcEnqueued)),
                   static_cast<unsigned long long>(ended));
            return false;
        }

        return true;
    }

    // 받는 쪽에서 돈 것의 차례와, 계속 있던 객체가 그대로인지다.
    bool IsHeardRight(uint32 client) noexcept {
        Guest& guest = guests_[client];
        ClientSide& mine = guest.rig->client;
        for (uint32 at = 0; at < Count; ++at) {
            Pair& pair = pairs_[client][at];
            const NetObjectId id = items_[at].id;
            const RpcEvents* events = id.IsNull() ? nullptr : mine.Get<RpcEvents>(id);
            const ObjectHandle handle = events != nullptr ? events->Handle() : ObjectHandle{};
            if (!pair.instance.IsNull()) {
                ++seen.kept;
                if (!(pair.instance == handle)) {
                    return Fail("it was made again", at, client);
                }
            } else if (pair.mustBeIn && events != nullptr) {
                const Optional<uint8> stream = mine.replication.StreamOf(id);
                const NetRpcPeer peer = Server().RpcPeerOf(guest.connection, id);
                // 앞의 것이 아직 남아 있을 수 있다.
                if (peer.state == NetRecordState::Present && stream && *stream == peer.stream) {
                    pair.instance = handle;
                }
            }

            if (events != nullptr && !AreCallsRight(*events, at, client)) {
                return false;
            }
        }

        const uint64 ended = mine.stats.Total(StatRpcExecuted) + mine.stats.Total(StatRpcEmpty) +
                             ReceiveDrops(mine.stats) + mine.replication.WaitingRpcCount();
        if (mine.stats.Total(StatRpcReceived) != ended ||
            !ReceivesAgree(mine.replication.RpcMeter(), mine.stats)) {
            printf("  client %u received calls that did not end\n", client);
            return false;
        }

        return true;
    }

    static uint64 ReceiveDrops(const NetStatBlock& stats) noexcept {
        uint64 total = 0;
        for (uint32 why = 0; why <= static_cast<uint32>(NetRpcDrop::WorldEnded); ++why) {
            const NetStat* drops =
                FindRpcDropStat(NetRpcStage::Receive, static_cast<NetRpcDrop>(why));
            total += drops != nullptr ? stats.Total(*drops) : 0;
        }

        return total;
    }

    bool AreCallsRight(const RpcEvents& events, uint32 at, uint32 client) noexcept {
        Pair& pair = pairs_[client][at];
        CHECK(!events.failed);
        if (!(pair.readOn == events.Handle())) {
            pair.readOn = events.Handle();
            pair.read = 0;
        }

        for (; pair.read < events.log.Size(); ++pair.read) {
            const int32 value = events.log[pair.read];
            if (value < 0) {
                if (-value <= pair.lastFlash) {
                    return Fail("an unreliable call ran twice", at, client);
                }

                pair.lastFlash = -value;
                ++seen.loud;
                continue;
            }

            const int32 number = value > LargeCall ? value - LargeCall : value;
            if (number <= pair.lastCall) {
                return Fail("a reliable call ran twice or late", at, client);
            }

            pair.lastCall = number;
            if (pair.nextCall != 0 && number >= pair.nextCall) {
                ++seen.calls;
                if (number != pair.nextCall) {
                    printf("  call %d came instead of %d\n", number, pair.nextCall);
                    return Fail("a reliable call is missing", at, client);
                }

                ++pair.nextCall;
            }
        }

        return true;
    }

    // ---- 끝 ----

    // 잃지도 바뀌지도 않는다. 모두 확정하고 더 들고 나지 않을 때까지 돈다.
    bool Settle() noexcept {
        for (Item& item : items_) {
            item.drift = Vec3d{};
        }

        const uint32 calm = 2 * (leave_ + filterLeave_) + 16;
        const uint32 limit = QuietLimit(calm);
        uint64 last = 0;
        for (uint32 pass = 0, quiet = 0; quiet < calm; ++pass) {
            Wander();
            if (!Pass(false)) {
                printf("  quiet pass %u\n", pass);
                return false;
            }

            uint64 scope = 0;
            bool isSettled = Server().Rpcs().HeldCalls() == 0;
            for (uint32 client = 0; client < Clients; ++client) {
                const uint32 connection = guests_[client].connection;
                isSettled = isSettled && Server().IsSettled(connection) &&
                            Server().Rpcs().PendingCalls(connection) == 0;
                for (uint32 at = 0; at < Count; ++at) {
                    scope = scope * 2 + (!items_[at].id.IsNull() && Has(at, client) ? 1 : 0);
                }
            }

            quiet = isSettled && scope == last ? quiet + 1 : 0;
            last = scope;
            if (quiet == 0) {
                seen.slowestQuiet = math::Max(seen.slowestQuiet, pass + 1);
            }

            if (pass > limit) {
                printf("  it is not quiet after %u passes\n", pass);
                return false;
            }
        }

        return true;
    }

    // 들고 나는 것이 의존의 사슬을 따라 끝까지 가고, 그 뒤 밀린 것이 모두 나갈 때까지다.
    uint32 QuietLimit(uint32 calm) noexcept {
        constexpr uint32 LongestInterval = 4 * 4; // minInterval과 net.lod의 가장 긴 것이다
        constexpr uint32 RecordBytes = 200;
        uint32 slowest = 0;
        for (const Guest& guest : guests_) {
            // 큰 RPC는 메시지로 가고 여기서는 한 패스에 하나쯤이다.
            const auto calls = static_cast<uint32>(Server().Rpcs().PendingCalls(guest.connection));
            const auto bytes = static_cast<uint32>(Server().Rpcs().PendingBytes(guest.connection));
            const uint32 rate = guest.rate != 0 ? guest.rate : 1'000;
            slowest = math::Max(slowest, calls + 2 * (bytes + 2 * Count * RecordBytes) / rate);
        }

        return Count * leave_ + Ceil(CellWaitMs / tickMs_) + filters_[0].slices +
               filters_[1].slices + LongestInterval + slowest + calm;
    }

    // 조용해진 뒤 두 쪽이 같다.
    bool Agrees() noexcept {
        for (uint32 client = 0; client < Clients; ++client) {
            Guest& guest = guests_[client];
            ClientSide& mine = guest.rig->client;
            if (mine.stats.Total(StatReplChecksumMismatch) != 0) {
                return Fail("a sum of the state differs", 0, client);
            }

            uint32 expected = 0;
            for (uint32 at = 0; at < Count; ++at) {
                const Item& item = items_[at];
                const Pair& pair = pairs_[client][at];
                const RpcEvents* events = mine.Get<RpcEvents>(item.id);
                const bool isKept =
                    Server().RecordState(guest.connection, item.id) == NetRecordState::Paused;
                expected += events != nullptr ? 1 : 0;
                if (Has(at, client) ? events == nullptr || events->score != ObjectOf(item).score
                                    : events != nullptr && !isKept) {
                    return Fail("the two sides differ", at, client);
                }

                if (pair.nextCall != 0 && pair.nextCall != item.called + 1) {
                    return Fail("the last reliable calls are missing", at, client);
                }
            }

            for (uint64 key = 1; key <= MaxKey; ++key) {
                const bool isBound = guest.serials[key] != 0 && isOpen_[key];
                expected += isBound ? LevelMembers : 0;
                if (isBound &&
                    guest.rig->StateOf(guest.serials[key]) != NetClientLevelState::Bound) {
                    printf("  client %u did not bind level %u\n", client, static_cast<uint32>(key));
                    return false;
                }
            }

            if (mine.replication.ObjectCount() != expected ||
                !IsDumpReceived(host_.server, mine, guest.connection)) {
                printf("  client %u has %u objects, not %u, or another state\n", client,
                       mine.replication.ObjectCount(), expected);
                return false;
            }
        }

        return true;
    }

    ReplicationTypes& types_;
    SystemAllocator system_;
    NFailAllocator failing_{system_};
    ScopedNetAllocatorOverride memory_{failing_};
    RandomStream random_;
    bool asks_;
    NetJobRunner* jobs_;
    bool measuresFields_;
    bool checksum_;
    double tickMs_ = 100.0;
    uint32 full_ = 1;  // 전체 판정 하나는 이 안에 있다(패스)
    uint32 leave_ = 1; // 까닭이 없어진 것이 나가는 데 걸리는 가장 긴 동안이다(패스)
    uint32 delayMs_ = 0;
    uint32 filterLeave_ = 0; // 필터의 떠남 지연이다(패스)
    uint32 now_ = 0;
    // host_가 끝날 때까지 산다.
    SaltedFilter filters_[Filters];
    LevelRig host_;
    Name names_[Filters];
    bool hasFilter_[Filters] = {};
    NetGroupId groups_[Groups];
    bool isOpen_[MaxKey + 1] = {};
    double openedMs_[MaxKey + 1] = {};
    Guest guests_[Clients] = {Guest(system_), Guest(system_), Guest(system_)};
    Pair pairs_[Clients][Count];
    Item items_[Count];
};

void Add(Seen& all, const Seen& one) noexcept {
    all.in += one.in;
    all.out += one.out;
    all.shut += one.shut;
    all.hidden += one.hidden;
    all.brought += one.brought;
    all.kept += one.kept;
    all.calls += one.calls;
    all.loud += one.loud;
    all.together += one.together;
    all.whys += one.whys;
    all.blocks += one.blocks;
    all.stays += one.stays;
    all.stops += one.stops;
    all.asks += one.asks;
    all.levels += one.levels;
    all.rejoined += one.rejoined;
    all.shortages += one.shortages;
    all.lost += one.lost;
    all.large += one.large;
    all.sharedFields += one.sharedFields;
    all.keptFields += one.keptFields;
    all.manyJobs += one.manyJobs;
    all.manyBatches += one.manyBatches;
    all.slowestQuiet = math::Max(all.slowestQuiet, one.slowestQuiet);
}

constexpr uint32 Seeds = 48;
constexpr uint32 Steps = 250;

TEST(NetServerWhole_RandomChangesKeepThePromises) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    NetJobWorkers workers(4);
    NetJobRunner judges;
    judges.SetWorkers(&workers.scheduler);
    Seen all;
    for (uint32 seed = 1; seed <= Seeds; ++seed) {
        if (seed % 2 == 0) {
            judges.SetParallel();
        } else {
            judges.SetShuffled(seed, 3);
        }

        auto scene = UniquePtr<WholeScene>::TryMake(
            types.allocator, types,
            SceneDesc{.seed = seed * 7'919, .judges = seed % 3 == 0 ? nullptr : &judges});
        REQUIRE(scene);
        if (!scene.Value()->Run(Steps)) {
            printf("  seed %u\n", seed);
            CHECK(false);
            return;
        }

        Add(all, scene.Value()->seen);
    }

    // 본 것이 없으면 통과해도 뜻이 없다. 하한은 잰 값의 절반쯤이다.
    CHECK((all.in > 120'000 && all.out > 170'000 && all.shut > 100'000));
    CHECK((all.hidden > 3'000 && all.brought > 11'000 && all.together > 270'000));
    CHECK((all.kept > 110'000 && all.calls > 4'700 && all.loud > 1'200 && all.whys > 28'000));
    CHECK((all.rejoined > 25 && all.shortages > 120 && all.lost > 2'400 && all.large > 780));
    CHECK((all.blocks > 17'000 && all.stays > 4'000 && all.stops > 11'000));
    CHECK((all.asks > 3'000 && all.levels > 8'500));
    CHECK((all.manyJobs > 150 && all.manyBatches > 50));
    CHECK((all.sharedFields > 3'000 && all.keptFields > 1'500));
    // 조용해진 뒤 끝나는 데 걸리는 패스다. 한도(QuietLimit)는 넉넉하므로 따로 본다.
    CHECK(all.slowestQuiet < 80);
}

// net.why를 부르든 말든, 쓰지 않는 자리를 놓든 말든 같은 패킷이 나간다. 같은 seed는 언제나 같다.
TEST(NetServerWhole_SameSeedsSendTheSameBytes) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    for (uint32 seed = 1; seed <= 6; ++seed) {
        uint64 digests[3] = {};
        for (uint32 turn = 0; turn < 3; ++turn) {
            auto scene = UniquePtr<WholeScene>::TryMake(
                types.allocator, types,
                SceneDesc{.seed = seed * 104'729, .asks = turn == 0, .keepsPages = turn == 2});
            REQUIRE(scene);
            CHECK(scene.Value()->Run(100));
            digests[turn] = scene.Value()->digest;
        }

        CHECK((digests[0] != 0 && digests[0] == digests[1] && digests[0] == digests[2]));
    }
}

// 연결을 판정하고 쓰는 작업을 번호 순으로, 섞은 순서와 worker 번호 여럿으로, 다른 스레드에서 돈다.
// 패킷과 센 것과 로그가 모두 같다.
TEST(NetServerWhole_EveryJobModeSendsTheSameBytes) {
    // 0은 번호 순, 1–3은 섞은 순서, 4는 다른 스레드, 5–7은 worker 1·4·8이다.
    constexpr uint32 Turns = 8;
    constexpr uint32 Elsewhere = 4;
    NetJobWorkers workers[] = {NetJobWorkers(1), NetJobWorkers(4), NetJobWorkers(8)};
    ReplicationTypes types;
    usize written = 0;
    for (uint32 seed = 1; seed <= 12; ++seed) {
        uint64 digests[Turns] = {};
        uint64 stats[Turns] = {};
        String logs[Turns] = {String(types.allocator), String(types.allocator),
                              String(types.allocator), String(types.allocator),
                              String(types.allocator), String(types.allocator),
                              String(types.allocator), String(types.allocator)};
        for (uint32 turn = 0; turn < Turns; ++turn) {
            LogCounter counter(types.allocator, &logs[turn]);
            NetJobRunner jobs;
            if (turn > Elsewhere) {
                jobs.SetWorkers(&workers[turn - Elsewhere - 1].scheduler);
            } else if (turn == Elsewhere) {
                jobs.SetElsewhere();
            } else if (turn != 0) {
                jobs.SetShuffled(uint64{seed} * 31 + turn, turn * 2 - 1);
            }

            auto scene = UniquePtr<WholeScene>::TryMake(types.allocator, types,
                                                        SceneDesc{.seed = seed * 15'485'863,
                                                                  .asks = false,
                                                                  .jobs = &jobs,
                                                                  .checksumInterval = seed % 3,
                                                                  .measuresFields = seed % 2 == 0});
            REQUIRE(scene);
            CHECK(scene.Value()->Run(120));
            digests[turn] = scene.Value()->digest;
            stats[turn] = scene.Value()->DigestStats();
            CHECK((digests[turn] != 0 && digests[turn] == digests[0] && stats[turn] == stats[0]));
            CHECK(logs[turn].View() == logs[0].View());
            written += logs[turn].View().ByteCount();
        }
    }

    CHECK(written != 0); // 견줄 로그가 있었다
}

} // namespace net_server_whole_random_tests_file
} // namespace rocks::net::test
