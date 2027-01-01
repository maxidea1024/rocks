#include "NetGameTestSupport.h"
#include "NetWorldFilterTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <ModuleLoader/ModuleLoader.h>
#include <NetReplication/NetServerReplication.h>
#include <Platform/Process.h>
#include <TestSupport/HostFailure.h>
#include <Platform/Atomics.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/ProcessProbe.h>
#include <World/Actor.generated.h>
#include <stdio.h>
#include <string.h>

// 게임이 NetHost로 필터와 우선순위를 정하는 시험이다(Docs/Design/GameNetworking 7.25–7.27절).
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace rocks::net::test::net_host_filter_tests_file {

using namespace net_game;
using Rule = GameRule::Rule;

namespace {

// 물은 접속자를 적어 두는 우선순위다.
class CountingPrioritizer final : public NetPrioritizer {
public:
    double Weigh(const NetFilterConnection& connection,
                 const NetPriorityObject& object) const noexcept override {
        platform::AtomicFetchAdd(&asked, 1u);
        platform::AtomicStore(&lastConnection, connection.connectionId);
        return object.engineWeight;
    }

    mutable uint32 asked = 0;
    mutable uint32 lastConnection = 0;
};

Name Named(Table& table, StringView text) noexcept {
    auto name = table.engine->Names().TryIntern(text);
    CHECK(name);
    return name ? name.Value() : Name{};
}

// 지금 World에 이 필터를 쓰는 Actor를 만든다.
ObjectHandle SpawnHidden(Table& table, StringView filter, uint32 data) noexcept {
    World& world = *table.Current();
    auto made = world.SpawnActor(PlacedType());
    CHECK(made);
    const ObjectHandle actor = made ? made.Value() : ObjectHandle{};
    CHECK(SetActorFilter(world, actor, NetFilterKind::Custom, Named(table, filter)));
    CHECK(SetActorFilterData(world, actor, data));
    CHECK(
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.SetReplicated(true); }));
    return actor;
}

uint32 ConnectionAt(Table& table, uint32 index) noexcept {
    uint32 connection = 0;
    table.WithNetPlayer(index, [&](NetPlayer& who) noexcept { connection = who.ConnectionId(); });
    return connection;
}

// 떠나는 중인 것은 받는 것이 아니다.
bool Receives(Table& table, uint32 index, ObjectHandle actor) noexcept {
    NetServerReplication& replication = *table.Host().ServerReplication();
    const NetRecordState state =
        replication.RecordState(LinkAt(table, index), replication.Find(actor));
    return state == NetRecordState::Creating || state == NetRecordState::Present;
}

void JoinAndStart(Table& table, uint32 index) noexcept {
    PeerClient& peer = table.Join(index);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
}

} // namespace

// 필터와 우선순위는 World가 바뀌어도 남고, World가 없는 동안에도 더하고 뺀다. 접속자의 값은
// 접속마다 처음부터다.
TEST(NetHostFilter_SurvivesTheWorld) {
    // 필터와 우선순위는 게임보다 오래 산다.
    const GameRule team(Rule::Team);
    GameRule late(Rule::Open);
    late.isOpen = true;
    const CountingPrioritizer prioritizer;
    Table table(NetMode::DedicatedServer);
    GameLogCounter logs(NetAllocator());
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    const Name teamName = Named(table, "Team");
    CHECK(host.AddFilter({}, team).Error() == ErrorCode::InvalidArgument);
    REQUIRE(host.AddFilter(teamName, team));
    CHECK(host.AddFilter(teamName, late).Error() == ErrorCode::AlreadyExists);
    host.SetPrioritizer(&prioritizer);

    for (uint32 round = 0; round < 2; ++round) {
        JoinAndStart(table, round);
        const uint32 connection = ConnectionAt(table, 0);
        const ObjectHandle flag = SpawnHidden(table, "Team", 1);
        table.Run(5);
        CHECK(!Receives(table, 0, flag));
        const uint32 weighed = prioritizer.asked;
        REQUIRE(host.SetFilterData(connection, 1));
        table.Run(5);
        CHECK((Receives(table, 0, flag) && prioritizer.asked > weighed));
        CHECK(prioritizer.lastConnection == connection);
        REQUIRE(host.SetFilterData(connection, 2));
        table.Run(5);
        CHECK(!Receives(table, 0, flag));
        if (round == 0) {
            REQUIRE(table.Open("Harbor"));
            CHECK(host.SetFilterData(connection, 1).Error() == ErrorCode::NotFound);
        }
    }

    REQUIRE(table.engine->DestroyWorld(table.Current(), EndPlayReason::Quit));
    REQUIRE(host.AddFilter(Named(table, "Late"), late));
    host.RemoveFilter(teamName);
    host.RemoveFilter(teamName);
    host.SetPrioritizer(nullptr);
    REQUIRE(table.Open("Arena"));
    JoinAndStart(table, 2);
    const uint32 weighed = prioritizer.asked;
    const ObjectHandle flag = SpawnHidden(table, "Late", 1);
    const ObjectHandle lost = SpawnHidden(table, "Team", 1);
    REQUIRE(host.SetFilterData(ConnectionAt(table, 0), 1));
    table.Run(5);
    CHECK((Receives(table, 0, flag) && !Receives(table, 0, lost)));
    CHECK((prioritizer.asked == weighed && logs.replicationErrors == 1)); // "Team"이 없다
    // 실행 중에 더하고 뺀 것은 다음 송신부터다.
    REQUIRE(host.AddFilter(teamName, team));
    host.RemoveFilter(Named(table, "Late"));
    table.Run(5);
    CHECK((!Receives(table, 0, flag) && Receives(table, 0, lost)));
}

// 아직 World에 들지 않은 접속자의 값은 들 때 넘어간다. 로그인하는 동안 정해도 된다.
TEST(NetHostFilter_ValuesWaitForTheWorld) {
    const GameRule team(Rule::Team);
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    REQUIRE(host.AddFilter(Named(table, "Team"), team));
    const ObjectHandle flags[] = {SpawnHidden(table, "Team", 7), SpawnHidden(table, "Team", 8)};

    PeerClient& early = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return early.accepted == 1; }));
    REQUIRE((host.PlayerCount() == 0 && early.started == 0));
    uint32 connection = 0;
    for (uint32 id = 1; id < 100 && connection == 0; ++id) {
        connection = host.ServerSession()->FindPlayer(id) != nullptr ? id : 0;
    }

    REQUIRE(connection != 0);
    REQUIRE((host.SetFilterData(connection, 3) && host.SetFilterData(connection, 7)));
    REQUIRE(table.RunUntil([&]() noexcept { return early.started == 1; }));
    table.Run(5);
    CHECK(ConnectionAt(table, 0) == connection);
    CHECK((Receives(table, 0, flags[0]) && !Receives(table, 0, flags[1])));

    table.state.onPostLogin = [](World& world, ObjectHandle controller) noexcept {
        auto player = world.With<PlayerController>(
            controller, [](PlayerController& value) noexcept { return value.PlayerHandle(); });
        REQUIRE(player);
        CHECK(rules->client->WithInstance([&](GameInstance& game) noexcept {
            uint32 joined = 0;
            CHECK(game.WithPlayer<NetPlayer>(
                player.Value(), [&](NetPlayer& who) noexcept { joined = who.ConnectionId(); }));
            CHECK(game.GetSubsystem<NetInstanceSubsystem>()->Host().SetFilterData(joined, 8));
        }));
    };
    JoinAndStart(table, 1);
    table.Run(5);
    CHECK((!Receives(table, 1, flags[0]) && Receives(table, 1, flags[1])));
    CHECK((Receives(table, 0, flags[0]) && !Receives(table, 0, flags[1])));

    for (const uint32 wrong : {0u, connection + 100}) {
        CHECK(host.SetFilterData(wrong, 7).Error() == ErrorCode::NotFound);
    }

    early.session.Disconnect();
    REQUIRE(table.RunUntil([&]() noexcept { return host.PlayerCount() == 1; }));
    CHECK(host.SetFilterData(connection, 7).Error() == ErrorCode::NotFound);
}

// 서버가 아니어도 필터를 더할 수 있다. 접속자가 없을 뿐이다.
TEST(NetHostFilter_WorksWithoutAServer) {
    const GameRule team(Rule::Team);
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    const Name name = Named(table, "Team");
    REQUIRE(host.AddFilter(name, team));
    CHECK(host.AddFilter(name, team).Error() == ErrorCode::AlreadyExists);
    host.SetPrioritizer(nullptr);
    CHECK(host.SetFilterData(1, 1).Error() == ErrorCode::NotFound);
    host.RemoveFilter(name);
    CHECK(host.AddFilter(name, team));
}

// 필터가 묻는 도중에 NetHost의 진단을 불러도 판정하는 중이라고만 답한다.
TEST(NetHostFilter_NothingIsToldWhileJudging) {
    class Asking final : public NetFilter {
    public:
        bool Allows(const NetFilterConnection& connection,
                    const NetFilterObject& object) const noexcept override {
            ++asked;
            StringBuilder<32> target(NetAllocator());
            target.AppendFormat("{}",
                                table->Host().ServerReplication()->Find(object.actor).Index());
            for (uint32 which = 0; which < 3; ++which) {
                StringBuilder<> text(NetAllocator());
                NetHost& host = table->Host();
                const auto told =
                    which == 0   ? host.DescribeWhy(target.View(), connection.connectionId, text)
                    : which == 1 ? host.DescribeObject(target.View(), connection.connectionId, text)
                                 : host.DescribeScope(connection.connectionId, text);
                isRefused = isRefused && told &&
                            text.View() == "the server is choosing what to send; ask again after "
                                           "this pass\n";
            }

            return true;
        }

        Table* table = nullptr;
        mutable uint32 asked = 0;
        mutable bool isRefused = true;
    };

    Asking asking;
    Table table(NetMode::DedicatedServer);
    asking.table = &table;
    table.config.gcWorkers = 0; // NetHost는 게임 스레드에서 쓴다
    REQUIRE(table.Start());
    JoinAndStart(table, 0);
    REQUIRE(table.Host().AddFilter(Named(table, "Asking"), asking));
    const ObjectHandle shown = SpawnHidden(table, "Asking", 0);
    table.Run(5);
    CHECK((asking.asked != 0 && asking.isRefused && Receives(table, 0, shown)));
}

// 두 곳 어디에 더하다 메모리가 없어도 더하지 않은 것과 같고 다시 더할 수 있다.
TEST(NetHostFilter_FailedAddsAreUndone) {
    uint32 failures = 0;
    bool reached = true;
    for (uint64 attempt = 1; reached; ++attempt) {
        REQUIRE(attempt < 10);
        SystemAllocator system;
        rocks::test::NFailAllocator failing(system);
        ScopedNetAllocatorOverride memory(failing);
        GameRule open(Rule::Open);
        open.isOpen = true;
        Table table(NetMode::DedicatedServer);
        table.config.gcWorkers = 1; // 필터의 자리는 worker마다 있다
        REQUIRE(table.Start());
        JoinAndStart(table, 0);
        NetHost& host = table.Host();
        const Name name = Named(table, "Open");
        failing.FailOnAttempt(attempt);
        const auto added = host.AddFilter(name, open);
        reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        CHECK(added.IsOk() == !reached);
        if (!added) {
            ++failures;
            CHECK(added.Error() == ErrorCode::OutOfMemory);
            const ObjectHandle hidden = SpawnHidden(table, "Open", 0);
            table.Run(3);
            CHECK((!Receives(table, 0, hidden) && open.asked == 0));
            REQUIRE(host.AddFilter(name, open));
        }

        const ObjectHandle shown = SpawnHidden(table, "Open", 0);
        table.Run(3);
        CHECK(Receives(table, 0, shown));
    }

    CHECK(failures >= 2); // 호스트의 것과 복제의 것이다. 복제의 것은 worker마다 는다
}

// 연결을 쓰는 작업의 자리를 잡지 못하면 상태만 멈춘다. 접속은 남고, 메모리가 생기면 잃은 것 없이
// 이어진다.
TEST(NetHostFilter_StateWaitsForTheMemoryOfItsJobs) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride memory(failing);
    GameRule open(Rule::Open);
    open.isOpen = true;
    Table table(NetMode::DedicatedServer);
    GameLogCounter logs(system);
    table.config.gcWorkers = 0; // 있으면 worker마다의 자리를 이미 잡아 두었다
    REQUIRE(table.Start());
    JoinAndStart(table, 0);
    JoinAndStart(table, 1);
    NetHost& host = table.Host();
    REQUIRE(host.AddFilter(Named(table, "Open"), open));
    const ObjectHandle hidden = SpawnHidden(table, "Open", 0);
    table.Run(10);
    NetServerReplication& replication = *host.ServerReplication();
    const NetObjectId id = replication.Find(hidden);
    const uint32 link = LinkAt(table, 0);
    REQUIRE(replication.RecordState(link, id) == NetRecordState::Present);
    const uint32 before = logs.errors;
    host.ServerSession()->Endpoint().Jobs().SetShuffled(1, 4);
    CHECK(table.Current()->DestroyActor(hidden));
    const uint32 frames = table.peers[0].frames;
    for (uint32 frame = 0; frame < 20; ++frame) {
        failing.FailFromAttempt(1);
        table.Step();
        failing.DisableFailure();
    }

    CHECK((logs.errors == before + 1 && table.peers[0].frames == frames));
    CHECK(replication.RecordState(link, id) == NetRecordState::Destroying);
    CHECK((table.peers[0].closed == 0 && table.peers[1].closed == 0));
    table.Run(10);
    CHECK((table.peers[0].frames > frames && logs.errors == before + 1));
    CHECK(replication.RecordState(link, id) == NetRecordState::None);
}

// 첫 송신부터 자리를 잡지 못해도 까닭을 한 번 남긴다. 자리가 생겼다가 다시 없어지면 또 남긴다.
TEST(NetHostFilter_ShortagesOfTheFirstSendAreLogged) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride memory(failing);
    Table table(NetMode::DedicatedServer);
    GameLogCounter logs(system);
    logs.expectedText = "There was no memory for the jobs that write the connections";
    REQUIRE(table.Start());
    NetJobRunner& jobs = table.Host().ServerSession()->Endpoint().Jobs();
    const auto starve = [&](uint32 workers) noexcept {
        jobs.SetShuffled(1, workers);
        for (uint32 frame = 0; frame < 5; ++frame) {
            failing.FailFromAttempt(1);
            table.Step();
            failing.DisableFailure();
        }
    };
    starve(4);
    CHECK(logs.expected == 1);
    table.Run(2);
    starve(8);
    CHECK(logs.expected == 2);
    JoinAndStart(table, 0);
    CHECK(logs.expected == 2);
}

// 필터를 모두 넘기지 못한 World는 열리지 않는다. 빠진 채 열리면 그것을 쓰는 Actor가 보이지 않는다.
TEST(NetHostFilter_WorldsOpenWithEveryFilter) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride memory(failing);
    const GameRule open(Rule::Open);
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    Name names[20];
    char text[] = "FilterA";
    for (Name& name : names) {
        name = Named(table, text);
        ++text[sizeof(text) - 2];
        REQUIRE(host.AddFilter(name, open));
    }

    uint32 failures = 0;
    bool reached = true;
    for (uint64 attempt = 1; reached; ++attempt) {
        failing.FailOnAttempt(attempt);
        const bool opened = table.Open("Harbor").IsOk();
        reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        failures += !opened;
        if (opened) {
            for (const Name name : names) {
                CHECK(host.ServerReplication()->AddFilter(name, open).Error() ==
                      ErrorCode::AlreadyExists);
            }
        }

        CHECK(!table.engine->IsExitRequested());
    }

    CHECK(failures > 5);
}

// 의존은 서버의 World가 있는 동안만 더하고, World와 함께 없어진다.
TEST(NetHostFilter_DependenciesEndWithTheWorld) {
    {
        Table table(NetMode::Standalone);
        REQUIRE(table.Start());
        NetHost& host = table.Host();
        CHECK(host.AddDependency({}, {}).Error() == ErrorCode::NotReady);
        host.RemoveDependency({}, {});
    }

    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    ObjectHandle old[2];
    for (uint32 round = 0; round < 2; ++round) {
        JoinAndStart(table, round);
        World& world = *table.Current();
        ObjectHandle actors[2];
        for (ObjectHandle& actor : actors) {
            auto made = world.SpawnActor(PlacedType());
            REQUIRE(made);
            actor = made.Value();
            WriteCullDistance(world, actor, static_cast<float>(Range));
        }

        const auto [source, target] = actors;
        MoveActor(world, target, Vec3d(1.0e7, 0.0, 0.0));
        CHECK(SetActorFilter(world, source, NetFilterKind::Always));
        CHECK(SetActorFilter(world, target, NetFilterKind::Spatial));
        for (const ObjectHandle actor : actors) {
            CHECK(world.With<Actor>(
                actor, [](Actor& value) noexcept { return value.SetReplicated(true); }));
        }

        if (round != 0) {
            CHECK(host.AddDependency(old[0], old[1]).Error() == ErrorCode::NotFound);
            host.RemoveDependency(old[0], old[1]);
        }

        table.Run(5);
        CHECK((Receives(table, 0, source) && !Receives(table, 0, target)));
        REQUIRE(host.AddDependency(source, target));
        table.Run(5);
        CHECK(Receives(table, 0, target));
        old[0] = source;
        old[1] = target;
        if (round == 0) {
            REQUIRE(table.engine->DestroyWorld(table.Current(), EndPlayReason::Quit));
            CHECK(host.AddDependency(source, target).Error() == ErrorCode::NotReady);
            host.RemoveDependency(source, target);
            REQUIRE(table.Open("Harbor"));
        }
    }
}

// 필터나 우선순위가 부른 동안 NetHost를 바꾸면 끝난다. 복제를 지나지 않는 함수도 그렇다.
namespace {

// 끝까지 갔다. 준비하다 실패하면 0이다.
constexpr int ProbeFinished = 3;

enum class Inner : uint8 {
    AddFilter,
    RemoveFilter,
    SetFilterData,
    SetPrioritizer,
    SetActorGroup,
    RemoveGroup,
    AddView,
    SetView,
    RemoveView,
    Kick,
    AddDependency,
    RemoveDependency,
    Look, // 읽는 함수는 불러도 된다
};

struct Probe {
    const char* mode;
    bool isFilter;
    Inner inner;
};

constexpr Probe Probes[] = {
    {"net-host-add-in-filter", true, Inner::AddFilter},
    {"net-host-remove-in-filter", true, Inner::RemoveFilter},
    {"net-host-data-in-filter", true, Inner::SetFilterData},
    {"net-host-prioritizer-in-filter", true, Inner::SetPrioritizer},
    {"net-host-group-in-filter", true, Inner::SetActorGroup},
    {"net-host-ungroup-in-filter", true, Inner::RemoveGroup},
    {"net-host-view-in-filter", true, Inner::AddView},
    {"net-host-move-view-in-filter", true, Inner::SetView},
    {"net-host-unview-in-filter", true, Inner::RemoveView},
    {"net-host-kick-in-filter", true, Inner::Kick},
    {"net-host-depend-in-filter", true, Inner::AddDependency},
    {"net-host-undepend-in-filter", true, Inner::RemoveDependency},
    {"net-host-look-in-filter", true, Inner::Look},
    {"net-host-data-in-weigh", false, Inner::SetFilterData},
    {"net-host-look-in-weigh", false, Inner::Look},
};

// 묻는 동안 NetHost의 함수를 부른다. 있지도 않은 것을 주므로 막지 않으면 오류로 돌아올 뿐이다.
class ChangingRule final : public NetFilter, public NetPrioritizer {
public:
    ChangingRule(Inner inner, bool isFilter) noexcept : inner_(inner), isFilter_(isFilter) {
    }

    bool Allows(const NetFilterConnection&, const NetFilterObject&) const noexcept override {
        if (isFilter_) {
            Enter();
        }

        return true;
    }

    double Weigh(const NetFilterConnection&, const NetPriorityObject&) const noexcept override {
        if (!isFilter_) {
            Enter();
        }

        return 1.0;
    }

    NetHost* host = nullptr;
    mutable uint32 looked = 0;

private:
    void Enter() const noexcept {
        if (host == nullptr) {
            return;
        }

        const Vec3d place;
        switch (inner_) {
        case Inner::AddFilter:
            (void)host->AddFilter({}, *this);
            break;
        case Inner::RemoveFilter:
            host->RemoveFilter({});
            break;
        case Inner::SetFilterData:
            (void)host->SetFilterData(0, 1);
            break;
        case Inner::SetPrioritizer:
            host->SetPrioritizer(nullptr);
            break;
        case Inner::SetActorGroup:
            (void)host->SetActorGroup({}, {});
            break;
        case Inner::RemoveGroup:
            (void)host->RemoveGroup({});
            break;
        case Inner::AddView:
            (void)host->AddView(0, place);
            break;
        case Inner::SetView:
            (void)host->SetView({}, place);
            break;
        case Inner::RemoveView:
            host->RemoveView({});
            break;
        case Inner::Kick:
            (void)host->TryKick(0, {});
            break;
        case Inner::AddDependency:
            (void)host->AddDependency({}, {});
            break;
        case Inner::RemoveDependency:
            host->RemoveDependency({}, {});
            break;
        case Inner::Look:
            break;
        }

        looked += host->PlayerCount();
    }

    Inner inner_;
    // 필터로 부른 동안에만 바꾼다. 거짓이면 우선순위로 부른 동안이다.
    bool isFilter_;
};

void ChangeWhileSending(const Probe& probe, int& result) noexcept {
    ChangingRule rule(probe.inner, probe.isFilter);
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    REQUIRE(host.AddFilter(Named(table, "Rule"), rule));
    host.SetPrioritizer(probe.isFilter ? nullptr : &rule);
    JoinAndStart(table, 0);
    (void)SpawnHidden(table, "Rule", 0);
    rule.host = &host;
    table.Run(5);
    rule.host = nullptr;
    result = rule.looked != 0 ? ProbeFinished : 0;
}

int HostProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    int result = 0;
    for (int argument = 0; argument < argc; ++argument) {
        for (const Probe& probe : Probes) {
            if (strcmp(argv[argument], probe.mode) != 0) {
                continue;
            }

            // 시험의 본문이 아니므로 호스트 묶음을 스스로 연다.
            ModuleLoader& modules = rocks::test::ProcessModules();
            if (modules.StartPhase(LoadingPhase::PostConfigInit).IsOk()) {
                ChangeWhileSending(probe, result);
                modules.ShutdownGroup(ModuleGroup::Host);
            }

            return result;
        }
    }

    return result;
}

bool RegisterProbes() noexcept {
    bool registered = true;
    for (const Probe& probe : Probes) {
        registered = rocks::test::RegisterProcessProbe(probe.mode, &HostProbe) && registered;
    }

    return registered;
}

const bool ProbesRegistered = RegisterProbes();

} // namespace

TEST(NetHostFilter_ChangingTheHostWhileSendingIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(ProbesRegistered);
    char executable[4096];
    usize executableBytes = 0;
    REQUIRE(platform::GetExecutablePath(executable, sizeof(executable), executableBytes));
    constexpr char ProbeSwitch[] = "--process-probe";
    for (const Probe& probe : Probes) {
        const platform::ProcessArgument arguments[] = {{ProbeSwitch, sizeof(ProbeSwitch) - 1},
                                                       {probe.mode, strlen(probe.mode)}};
        platform::ProcessStartInfo info;
        info.executable = executable;
        info.executableBytes = executableBytes;
        info.arguments = arguments;
        info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
        info.output = platform::ProcessStreamMode::Null;
        info.error = platform::ProcessStreamMode::Pipe;
        char error[4096] = {};
        platform::ProcessRunOptions options;
        options.error = error;
        options.errorCapacity = sizeof(error) - 1;
        const platform::ProcessRunResult run = platform::RunProcess(info, options);
        REQUIRE((run.status && !run.timedOut));
        const bool finished =
            run.exit.kind == platform::ProcessExitKind::Exited && run.exit.code == ProbeFinished;
        const bool reported =
            strstr(error, "NetHost was changed from a NetFilter or a NetPrioritizer") != nullptr;
        const bool allowed = probe.inner == Inner::Look;
        CHECK((finished == allowed && reported == !allowed));
        if (finished != allowed || reported == allowed) {
            printf("  %s: %.300s\n", probe.mode, error);
        }
    }
}

} // namespace rocks::net::test::net_host_filter_tests_file
