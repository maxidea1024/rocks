#include "NetGameRpcTestSupport.h"
#include "NetPlacementTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 두 엔진에서, 서버만 옮기는 것을 클라이언트가 조금 뒤의 시각으로 매끄럽게 보는지다(Docs/Design/
// GameNetworking 9.25절). 계산은 NetViewClock과 NetPlacementTrack의 시험이 본다.

namespace rocks::net::test::net_host_interpolation_tests_file {

using namespace net_game_rpc;
using world_fixture::PlacedActor;

namespace {

// 서버 frame마다 가는 거리다(cm).
constexpr double StepX = 5.0;

struct MovingGames : Games {
    explicit MovingGames(config::ConfigContext* clientSettings = nullptr) noexcept
        : Games(clientSettings) {
        Join();
        rules = &server.state;
        actor = SpawnReplicated<PlacedActor>(server);
        REQUIRE(RunUntil([&]() noexcept { return !Remote(actor).IsNull(); }));
        mine = Remote(actor);
        Games::Run(Second);
    }

    double There() noexcept {
        return LocationOf(*server.Current(), actor).x;
    }

    double Here() noexcept {
        return LocationOf(*client.Current(), mine).x;
    }

    void Put(double x, double speed) noexcept {
        World& world = *server.Current();
        MoveActor(world, actor, {x, 0.0, 0.0});
        CHECK(world.With<SceneComponent>(RootOf(world, actor),
                                         [speed](SceneComponent& scene) noexcept {
                                             scene.SetComponentVelocity({speed, 0.0, 0.0});
                                         }));
    }

    // 서버에서 고르게 움직이며 frames만큼 돈다.
    void Move(uint32 frames) noexcept {
        for (uint32 frame = 0; frame < frames; ++frame) {
            x += StepX;
            Put(x, StepX * Second);
            const double before = Here();
            Step();
            const double moved = Here() - before;
            least = math::Min(least, moved);
            most = math::Max(most, moved);
        }
    }

    void Forget() noexcept {
        least = 1.0e9;
        most = -1.0e9;
    }

    ObjectHandle actor;
    ObjectHandle mine;
    double x = 0.0;
    double least = 1.0e9;
    double most = -1.0e9;
};

} // namespace

// 움직이는 동안 몇 tick 뒤에서 frame마다 고르게 가고, 멈추면 서버의 자리에 닿는다.
TEST(NetHostInterpolation_FollowsEvenlyAndArrives) {
    MovingGames games;
    games.Move(Second);
    games.Forget();
    games.Move(2 * Second);
    const double behind = (games.There() - games.Here()) / StepX;
    CHECK(behind > 1.0);
    CHECK(behind < 12.0); // 상한 200 ms에 오가는 것이다
    // 뒤로 가거나 튀지 않는다.
    CHECK(games.least > StepX * 0.8);
    CHECK(games.most < StepX * 1.2);
    games.Put(games.x, 0.0);
    games.Run(Second);
    CHECK(math::Abs(games.There() - games.Here()) <= LocalTolerance);
}

// 끄면 받은 것을 바로 놓는다. 도는 동안 바꿔도 된다.
TEST(NetHostInterpolation_CanBeTurnedOff) {
    SettingsTable settings;
    MovingGames games(&settings.fixture.Context());
    games.Move(2 * Second);
    const double delayed = games.There() - games.Here();
    settings.Set("net.interp.max_delay_ms", "0");
    games.Move(Second);
    const double atOnce = games.There() - games.Here();
    CHECK(atOnce < delayed - StepX);
    settings.Set("net.interp.max_delay_ms", "200");
    games.Move(2 * Second);
    CHECK(games.There() - games.Here() > atOnce + StepX);
}

// 서버가 멈추거나 시간 배율이 0이면 보는 시각도 멈추고, 풀리면 튀지 않고 이어 간다.
TEST(NetHostInterpolation_StopsWithTheServer) {
    // 멈춘 것을 듣는 동안 마지막 자리까지 가지 않게 넉넉히 뒤를 본다.
    SettingsTable settings;
    settings.Set("net.interp.min_delay_ms", "150");
    MovingGames games(&settings.fixture.Context());
    World& server = *games.server.Current();
    const auto hold = [&](auto&& stop, auto&& go) noexcept {
        games.Move(2 * Second);
        const double delay = games.There() - games.Here();
        stop();
        games.Run(10);
        const double here = games.Here();
        CHECK(here < games.There() - StepX); // 마지막 자리까지 가 버리지 않는다
        games.Run(Second);
        CHECK(games.Here() == here);
        go();
        games.Forget();
        games.Move(2 * Second);
        CHECK(games.least >= 0.0);
        CHECK(games.most < StepX * 3.0);
        CHECK(math::Abs(games.There() - games.Here() - delay) <= StepX * 2.0);
    };
    hold([&]() noexcept { server.SetPaused(true); }, [&]() noexcept { server.SetPaused(false); });
    hold([&]() noexcept { CHECK(server.Clock().SetTimeScale(0.0)); },
         [&]() noexcept { CHECK(server.Clock().SetTimeScale(1.0)); });

    // 멈춘 동안 옮긴 것도 풀리면 닿는다.
    server.SetPaused(true);
    games.Run(10);
    games.Put(games.x + 30.0, 0.0);
    games.Run(10);
    server.SetPaused(false);
    games.Run(Second);
    CHECK(math::Abs(games.There() - games.Here()) <= LocalTolerance);
}

} // namespace rocks::net::test::net_host_interpolation_tests_file
