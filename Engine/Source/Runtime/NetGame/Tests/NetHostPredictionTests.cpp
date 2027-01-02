#include "NetGameRpcTestSupport.h"

#include <Core/Assert.h>
#include <Gameplay/NetStepSubsystem.h>
#include <NetGame/NetGameStats.h>
#include <ReflectionTestFixtures/NetInputFixture.generated.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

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
        static_cast<InputMove*>(input)->forward = static_cast<float>(produced % 20) * 0.1f - 1.0f;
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
    NetHost* leaves = nullptr;
};

Result<void> RegisterRunnerTypes(TypeRegistry& types) noexcept {
    CHECK(GeneratedType<reflection_fixture::ReplicatedStance>::Register(types));
    CHECK(GeneratedType<InputMove>::Register(types));
    CHECK(GeneratedType<PredictedActor>::Register(types));
    CHECK(RegisterNativeClass<Runner>(types));
    return RegisterTestTypes(types);
}

struct PredictionGames : public Games {
    PredictionGames() noexcept : Games(GamesSetup{.registerTypes = &RegisterRunnerTypes}) {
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

} // namespace rocks::net::test::net_host_prediction_tests_file
