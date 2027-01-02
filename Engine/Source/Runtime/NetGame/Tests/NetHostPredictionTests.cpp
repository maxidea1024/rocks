#include "NetGameRpcTestSupport.h"
#include "NetPlacementTestSupport.h"

#include <Core/Assert.h>
#include <Gameplay/NetStepSubsystem.h>
#include <NetGame/NetGameStats.h>
#include <ReflectionTestFixtures/NetInputFixture.generated.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/PredictedActorFixture.generated.h>

// 두 엔진에서 클라이언트의 예측이 서버와 맞는지, 어긋나면 한 번에 고쳐지는지다(Docs/Design/
// GameNetworking 9.22·9.23절). 무엇을 견줄지의 계산은 NetPredictionPlan의 시험이 본다.

namespace rocks::net::test::net_host_prediction_tests_file {

using namespace net_game_rpc;
using reflection_fixture::InputMove;
using world_fixture::PredictedActor;

namespace {

constexpr uint32 NoteCount = 512;

// 실제 상태(at, charge_)는 따로 두고 복제하는 필드에는 스텝의 끝에 담는다.
class Runner final : public PredictedActor, public NetSteppable {
    ROCKS_NATIVE_TYPE(Runner, PredictedActor, 0x5c21f09ad7e3460bull, 0xa3f4186be05d72c9ull)

public:
    explicit Runner(Allocator& allocator) noexcept : PredictedActor(allocator) {
    }

    void OnStart() noexcept override {
        CHECK(GetWorld().GetSubsystem<NetStepSubsystem>()->Register(*this));
    }

    NetInputType InputType() const noexcept override {
        return NetInputType::Of<InputMove>();
    }

    void ProduceInput(void* input) noexcept override {
        ++produced;
        static_cast<InputMove*>(input)->forward =
            isIdle ? 0.0f : static_cast<float>(produced % 20) * 0.1f - 1.0f;
    }

    void NetStep(const NetStepContext& context) noexcept override {
        // 보내는 정밀도에 떨어지지 않는 값이다.
        at.x += static_cast<double>(context.Input<InputMove>().forward) * 0.137;
        if (context.Has(NetStepFlags::Authority) && push != 0) {
            at.y += push;
            ++charged;
            push = 0;
        }

        if (context.Has(NetStepFlags::Resimulating)) {
            ++reruns;
            CHECK(!context.Has(NetStepFlags::FirstRun));
            if (leaves != nullptr) {
                leaves->Disconnect();
                leaves = nullptr;
            }
        } else {
            CHECK(context.Has(NetStepFlags::FirstRun));
            ++firstRuns;
        }

        last = context.tick;
    }

    void CaptureState() noexcept override {
        place = at;
        charge = charged;
        places[last % NoteCount] = {last, at};
    }

    void RestoreState() noexcept override {
        ++restores;
        at = place;
        charged = charge;
    }

    struct Place {
        uint64 tick = 0;
        Vec3d at{};
    };

    Vec3d at{};
    int32 charged = 0;
    int32 push = 0;
    Place places[NoteCount];
    uint64 last = 0;
    uint32 produced = 0;
    uint32 firstRuns = 0;
    uint32 reruns = 0;
    uint32 restores = 0;
    bool isIdle = false;
    NetHost* leaves = nullptr;
};

// 루트를 스스로 옮긴다. 다른 것에 붙어 있는 동안에는 가만히 있는다.
class RootRunner final : public PredictedActor, public NetSteppable {
    ROCKS_NATIVE_TYPE(RootRunner, PredictedActor, 0x7be9d1024cf583a6ull, 0x94c0ea5731db2f68ull)

public:
    explicit RootRunner(Allocator& allocator) noexcept : PredictedActor(allocator) {
    }

    void OnStart() noexcept override {
        CHECK(GetWorld().GetSubsystem<NetStepSubsystem>()->Register(*this));
    }

    NetInputType InputType() const noexcept override {
        return NetInputType::Of<InputMove>();
    }

    void ProduceInput(void* input) noexcept override {
        static_cast<InputMove*>(input)->forward = 1.0f;
    }

    bool MovesRoot() const noexcept override {
        return true;
    }

    void NetStep(const NetStepContext& context) noexcept override {
        last = context.tick;
        if (!isFrozen && IsLoose()) {
            MoveTo(ActorLocation() +
                   Vec3d(static_cast<double>(context.Input<InputMove>().forward) * 0.137, 0, 0));
        }
    }

    void CaptureState() noexcept override {
        place = ActorLocation();
        places[last % NoteCount] = place;
    }

    void RestoreState() noexcept override {
        if (IsLoose()) {
            MoveTo(place);
        }
    }

    bool IsLoose() noexcept {
        return ParentOf(GetWorld(), RootComponent()).IsNull();
    }

    void MoveTo(const Vec3d& location) noexcept {
        MoveComponent(GetWorld(), RootComponent(), location);
    }

    Vec3d places[NoteCount];
    uint64 last = 0;
    bool isFrozen = false;
};

// 상태가 커서 묶음에 들지 못한다.
class LargeRunner final : public world_fixture::LargePredictedActor, public NetSteppable {
    ROCKS_NATIVE_TYPE(LargeRunner, world_fixture::LargePredictedActor, 0x2ad8730fe61b94c5ull,
                      0xc96e15f84da073b2ull)

public:
    explicit LargeRunner(Allocator& allocator) noexcept : LargePredictedActor(allocator) {
    }

    void OnStart() noexcept override {
        CHECK(GetWorld().GetSubsystem<NetStepSubsystem>()->Register(*this));
    }

    void NetStep(const NetStepContext& context) noexcept override {
        last = context.tick;
    }

    uint64 last = 0;
};

Result<void> RegisterRunnerTypes(TypeRegistry& types) noexcept {
    CHECK(GeneratedType<reflection_fixture::ReplicatedStance>::Register(types));
    CHECK(GeneratedType<InputMove>::Register(types));
    CHECK(RegisterNativeClass<Runner>(types));
    CHECK(RegisterNativeClass<RootRunner>(types));
    CHECK(RegisterNativeClass<LargeRunner>(types));
    return RegisterTestTypes(types);
}

struct PredictionGames : public Games {
    explicit PredictionGames(config::ConfigContext* settings = nullptr) noexcept
        : Games(GamesSetup{.client = settings, .registerTypes = &RegisterRunnerTypes}) {
        Join();
        rules = &server.state;
        runner = SpawnReplicated<Runner>(server, ControllerAt(server, 0));
        CHECK(server.Host().AddToPredictionGroup(runner));
        CHECK(RunUntil(
            [&]() noexcept { return Ours([](Runner& value) { return value.last; }) != 0; }));
        // 시작할 때의 어긋남은 여기서 다 고쳐진다.
        Run(3 * Second);
    }

    template <class Function>
    uint64 Ours(Function&& function) noexcept {
        const auto value = client.Current()->With<Runner>(
            Remote(runner), [&](Runner& found) noexcept { return uint64{function(found)}; });
        return value ? value.Value() : 0;
    }

    template <class Function>
    uint64 Theirs(Function&& function) noexcept {
        const auto value = server.Current()->With<Runner>(
            runner, [&](Runner& found) noexcept { return uint64{function(found)}; });
        CHECK(value);
        return value ? value.Value() : 0;
    }

    double Count(const NetStat& stat) noexcept {
        NetConnection* connection = client.Host().ClientSession()->Connection();
        CHECK(connection != nullptr);
        return connection != nullptr ? connection->Stats().Total(stat) : 0.0;
    }

    // 서버가 마지막으로 돌린 count tick의 자리가 두 쪽에서 같은지다.
    bool AgreesOn(uint32 count) noexcept {
        bool same = true;
        CHECK(server.Current()->With<Runner>(runner, [&](Runner& theirs) noexcept {
            CHECK(client.Current()->With<Runner>(Remote(runner), [&](Runner& ours) noexcept {
                for (uint32 back = 0; back < count; ++back) {
                    const Runner::Place& there = theirs.places[(theirs.last - back) % NoteCount];
                    const Runner::Place& here = ours.places[(theirs.last - back) % NoteCount];
                    same = same && there.tick == theirs.last - back && here.tick == there.tick &&
                           here.at == there.at;
                }
            }));
        }));
        return same;
    }

    ObjectHandle runner;
};

} // namespace

// 같은 입력과 같은 값에서 시작하므로 한 번도 어긋나지 않는다.
TEST(NetHostPrediction_AgreesWithTheServer) {
    PredictionGames games;
    const double matched = games.Count(StatPredictMatched);
    const double corrections = games.Count(StatPredictCorrections);
    games.Run(5 * Second);
    CHECK(games.AgreesOn(4 * Second));
    CHECK(games.Count(StatPredictMatched) > matched + 20);
    CHECK(games.Count(StatPredictCorrections) == corrections);
    CHECK(games.Count(StatPredictSnaps) == 0);
    // 움직이는 값은 스텝마다 보내는 정밀도로 줄인다.
    CHECK(games.Theirs([](Runner& value) { return value.restores; }) > 4 * Second);
}

// 서버에서만 일어난 일은 한 번의 재실행으로 따라잡고 한 번만 알린다.
TEST(NetHostPrediction_CorrectsWhatOnlyTheServerKnew) {
    PredictionGames games;
    const double corrections = games.Count(StatPredictCorrections);
    const uint64 reruns = games.Ours([](Runner& value) { return value.reruns; });
    const uint64 calls = games.Ours([](Runner& value) { return uint32(value.chargeCalls); });
    const uint64 ticks = games.Ours([](Runner& value) { return value.last - value.firstRuns; });
    (void)games.Theirs([](Runner& value) {
        value.push = 7;
        return 0u;
    });
    REQUIRE(games.RunUntil(
        [&]() noexcept { return games.Count(StatPredictCorrections) > corrections; }));
    games.Run(2 * Second);
    CHECK(games.Count(StatPredictCorrections) == corrections + 1);
    CHECK(games.Ours([](Runner& value) { return uint32(value.at.y); }) == 7);
    CHECK(games.Ours([](Runner& value) { return uint32(value.charged); }) == 1);
    CHECK(games.Ours([](Runner& value) { return uint32(value.chargeCalls); }) == calls + 1);
    CHECK(games.AgreesOn(Second));
    const uint64 ran = games.Ours([](Runner& value) { return value.reruns; }) - reruns;
    CHECK((ran > 0 && ran <= 60));
    // 재실행은 새 tick을 세지 않는다.
    CHECK(games.Ours([](Runner& value) { return value.last - value.firstRuns; }) == ticks);
}

// 다시 돌릴 tick이 한도를 넘으면 서버의 값에서 이어 가고, 그 뒤로 다시 맞는다.
TEST(NetHostPrediction_GoesOnFromTheServerPastTheLimit) {
    SettingsTable settings;
    settings.Set("net.predict.max_resim_ticks", "0");
    PredictionGames games(&settings.fixture.Context());
    // 다시 돌리지 않으면 그사이의 입력을 잃는다. 입력이 멈춰야 맞는다.
    (void)games.Ours([](Runner& value) {
        value.isIdle = true;
        return 0u;
    });
    games.Run(2 * Second);
    const double snaps = games.Count(StatPredictSnaps);
    (void)games.Theirs([](Runner& value) {
        value.push = 7;
        return 0u;
    });
    REQUIRE(games.RunUntil([&]() noexcept { return games.Count(StatPredictSnaps) > snaps; }));
    games.Run(Second);
    CHECK(games.AgreesOn(20));
    CHECK(games.Count(StatPredictSnaps) == snaps + 1);
    CHECK(games.Ours([](Runner& value) { return uint32(value.at.y); }) == 7);
    CHECK(games.Ours([](Runner& value) { return value.reruns; }) == 0);
}

// 이쪽에서만 고친 값은 서버의 값으로 돌아간다.
TEST(NetHostPrediction_UndoesWhatOnlyTheClientDid) {
    PredictionGames games;
    (void)games.Ours([](Runner& value) {
        value.at.z = 50.0;
        return 0u;
    });
    games.Run(2 * Second);
    CHECK(games.Ours([](Runner& value) { return uint32(value.at.z != 0.0); }) == 0);
    CHECK(games.AgreesOn(Second));
}

// 다시 돌리는 스텝에서 접속을 끊어도 된다.
TEST(NetHostPrediction_ARerunMayLeaveTheServer) {
    PredictionGames games;
    rules = &games.client.state;
    (void)games.Ours([&](Runner& value) {
        value.leaves = &games.client.Host();
        value.at.z = 50.0;
        return 0u;
    });
    games.ExpectClosed(NetCloseReason::Quit, false);
}

// 고친 것을 듣는 코드가 접속을 끊어도 된다.
TEST(NetHostPrediction_ACorrectionMayLeaveTheServer) {
    PredictionGames games;
    rules = &games.client.state;
    World& world = *games.client.Current();
    uint32 heard = 0;
    REQUIRE(world.Objects().TrySubscribeAll(
        world.Access(), games.Remote(games.runner),
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            if (NetApplyContext::Current().kind == NetApplyKind::Reconcile && ++heard == 1) {
                games.client.Host().Disconnect();
            }
        })));
    (void)games.Theirs([](Runner& value) {
        value.push = 7;
        return 0u;
    });
    games.ExpectClosed(NetCloseReason::Quit, false);
    CHECK(heard == 1);
}

// 루트를 옮기는 구성원은 서버의 자리를 따르지 않는다. 묶음을 떠나면 서버의 자리로 돌아간다.
TEST(NetHostPrediction_MovesItsOwnRoot) {
    PredictionGames games;
    rules = &games.server.state;
    World& server = *games.server.Current();
    World& client = *games.client.Current();
    const ObjectHandle actor =
        SpawnReplicated<RootRunner>(games.server, ControllerAt(games.server, 0));
    REQUIRE(games.RunUntil([&]() noexcept { return !games.Remote(actor).IsNull(); }));
    const ObjectHandle mine = games.Remote(actor);
    games.Run(Second);
    CHECK(client.IsActorMovedByServer(mine));

    const auto agrees = [&]() noexcept {
        bool same = true;
        CHECK(server.With<RootRunner>(actor, [&](RootRunner& theirs) noexcept {
            CHECK(client.With<RootRunner>(mine, [&](RootRunner& ours) noexcept {
                same = ours.last > theirs.last;
                for (uint32 back = 0; back < Second; ++back) {
                    const uint64 at = (theirs.last - back) % NoteCount;
                    same = same && ours.places[at] == theirs.places[at];
                }
            }));
        }));
        return same;
    };
    CHECK(games.server.Host().AddToPredictionGroup(actor));
    games.Run(3 * Second);
    CHECK(!client.IsActorMovedByServer(mine));
    CHECK(agrees());
    const double corrections = games.Count(StatPredictCorrections);
    games.Run(3 * Second);
    CHECK(agrees());
    CHECK(games.Count(StatPredictCorrections) == corrections);

    // 붙어 있는 동안에는 서버의 자리를 따르고 떼면 다시 스스로 옮긴다.
    const ObjectHandle carrier = SpawnReplicated<world_fixture::PlacedActor>(games.server);
    REQUIRE(games.RunUntil([&]() noexcept { return !games.Remote(carrier).IsNull(); }));
    AttachActor(server, actor, RootOf(server, carrier));
    games.Run(Second);
    CHECK(client.IsActorMovedByServer(mine));
    CHECK(ParentOf(client, RootOf(client, mine)) == RootOf(client, games.Remote(carrier)));
    DetachActor(server, actor);
    games.Run(3 * Second);
    CHECK(!client.IsActorMovedByServer(mine));
    CHECK(ParentOf(client, RootOf(client, mine)).IsNull());
    CHECK(agrees());

    // 서버는 멈춘 채 묶음에서 빠진다. 그 뒤로 이동이 없어도 앞서 간 만큼 돌아온다.
    CHECK(
        server.With<RootRunner>(actor, [](RootRunner& value) noexcept { value.isFrozen = true; }));
    games.server.Host().RemoveFromPredictionGroup(actor);
    games.Run(Second);
    CHECK(client.IsActorMovedByServer(mine));
    CHECK(IsNear(LocationOf(client, mine), LocationOf(server, actor), 0.1));
}

// 예측하는 상태가 한 패킷에 들지 않는 것은 서버만 돌린다.
TEST(NetHostPrediction_LeavesOutWhatIsTooLarge) {
    PredictionGames games;
    rules = &games.server.state;
    const ObjectHandle large =
        SpawnReplicated<LargeRunner>(games.server, ControllerAt(games.server, 0));
    CHECK(games.server.Host().AddToPredictionGroup(large));
    REQUIRE(games.RunUntil([&]() noexcept { return !games.Remote(large).IsNull(); }));
    games.Run(2 * Second);
    CHECK(games.server.Current()->With<LargeRunner>(
        large, [](LargeRunner& value) noexcept { CHECK(value.last != 0); }));
    CHECK(games.client.Current()->With<LargeRunner>(
        games.Remote(large), [](LargeRunner& value) noexcept { CHECK(value.last == 0); }));
    // 나머지는 그대로 예측한다.
    CHECK(games.AgreesOn(Second));
}

} // namespace rocks::net::test::net_host_prediction_tests_file
