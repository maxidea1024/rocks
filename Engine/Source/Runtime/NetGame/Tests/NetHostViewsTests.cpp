#include "NetGameTestSupport.h"
#include "NetInterestTestSupport.h"
#include "NetPlayerTestSupport.h"
#include "NetPrefabCompanionTestSupport.h"

#include <Base/InitializerList.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <NetGame/NetGameStats.h>
#include <NetReplication/NetServerReplication.h>
#include <Platform/PlatformMath.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

// 접속자가 어디를 보는지와 거리와 무관하게 받는 것의 시험이다(Docs/Design/GameNetworking 7.16절).
namespace rocks::net::test::net_host_views_tests_file {

using namespace net_game;
using player::PlayedPawn;
using world_fixture::PlacedActor;

namespace {

constexpr double Side = -Away;
// 떠남 지연과 판정 간격, 없어졌다는 답이 오는 데 넉넉한 frame이다.
constexpr uint32 LeaveFrames = 40;

// 접속자 하나가 들어온 전용 서버다. 시작할 때 받은 Pawn은 루트가 없어 볼 자리가 되지 않는다.
struct Watched {
    explicit Watched(const NetReplicationSettings& settings = {},
                     config::ConfigContext* context = nullptr) noexcept
        : table(NetMode::DedicatedServer) {
        logs.expectedText = "looks at nothing";
        table.state.host.replication = settings;
        table.config.settings = context;
        REQUIRE(table.Start());
        Join(0);
        near0 = Thing(0.0);
        nearAway = Thing(Away);
        nearSide = Thing(Side);
        table.Run(5);
    }

    void Join(uint32 index) noexcept {
        PeerClient& peer = table.Join(index);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
        controller = ControllerAt(table, 0);
        table.WithNetPlayer(0, [&](NetPlayer& who) noexcept { connection = who.ConnectionId(); });
        // 처음 받은 Pawn을 없앤다. 볼 자리가 하나도 없다.
        REQUIRE(Here().DestroyActor(player::PawnOf(Here(), controller)));
        table.Run(2);
    }

    World& Here() noexcept {
        return *table.Current();
    }

    // 자리가 x인, 반경 1,000 cm인 것이다.
    ObjectHandle Thing(double x) noexcept {
        auto made = Here().SpawnActor<PlacedActor>();
        CHECK(made);
        const ObjectHandle actor = made ? made.Value() : ObjectHandle{};
        MoveActor(Here(), actor, Vec3d(x, 0.0, 0.0));
        WriteFilter(Here(), actor, NetFilterKind::Spatial);
        WriteCullDistance(Here(), actor, static_cast<float>(Range));
        CHECK(Here().With<Actor>(actor,
                                 [](Actor& value) noexcept { return value.SetReplicated(true); }));
        return actor;
    }

    // 루트가 x에 있는 Pawn이다.
    ObjectHandle Body(double x) noexcept {
        auto made = Here().SpawnActor<PlayedPawn>();
        CHECK(made);
        const ObjectHandle pawn = made ? made.Value() : ObjectHandle{};
        auto root = Here().AddComponent<SceneComponent>(pawn);
        CHECK(root);
        CHECK(Here().With<Actor>(pawn, [&](Actor& value) noexcept {
            return value.SetRootComponent(root ? root.Value() : ObjectHandle{});
        }));
        MoveActor(Here(), pawn, Vec3d(x, 0.0, 0.0));
        return pawn;
    }

    void Possess(ObjectHandle pawn) noexcept {
        CHECK(Here().With<Controller>(
            controller, [pawn](Controller& value) noexcept { return value.Possess(pawn); }));
    }

    void Look(ObjectHandle target, double blendSeconds = 0.0) noexcept {
        ViewTargetBlend blend;
        blend.blendTime = blendSeconds;
        CHECK(Here().With<PlayerController>(controller, [&](PlayerController& value) noexcept {
            value.SetViewTargetWithBlend(target, blend);
        }));
    }

    void StartAt(double x) noexcept {
        CHECK(Here().With<PlayerController>(controller, [x](PlayerController& value) noexcept {
            return value.SetStreamingOrigin(Vec3d(x, 0.0, 0.0));
        }));
    }

    bool Sees(ObjectHandle actor) noexcept {
        NetServerReplication& replication = *table.Host().ServerReplication();
        const NetObjectId id = replication.Find(actor);
        const NetRecordState state =
            id.IsNull() ? NetRecordState::None : replication.RecordState(LinkAt(table, 0), id);
        return state == NetRecordState::Creating || state == NetRecordState::Present;
    }

    // 0, Away, Side의 것이 차례로 보이는지다.
    bool Sees(bool zero, bool away, bool side) noexcept {
        const bool same = Sees(near0) == zero && Sees(nearAway) == away && Sees(nearSide) == side;
        if (!same) {
            printf("  sees %d %d %d\n", Sees(near0), Sees(nearAway), Sees(nearSide));
        }

        return same;
    }

    // frames 동안 계속 그런지다.
    bool Keeps(bool zero, bool away, bool side, uint32 frames) noexcept {
        for (uint32 frame = 0; frame < frames; ++frame) {
            table.Step();
            if (!Sees(zero, away, side)) {
                return false;
            }
        }

        return true;
    }

    // 눈의 높이보다 반경이 작은 Pawn이다. 그 눈에서 재면 자신도 멀다.
    ObjectHandle Tiny(double x) noexcept {
        const ObjectHandle pawn = Body(x);
        WriteFilter(Here(), pawn, NetFilterKind::Spatial);
        WriteCullDistance(Here(), pawn, 10.0f);
        CHECK(Here().With<Actor>(pawn,
                                 [](Actor& value) noexcept { return value.SetReplicated(true); }));
        return pawn;
    }

    // net.why가 이 접속자와 actor에 대해 이렇게 말하는지다.
    bool Says(ObjectHandle actor, StringView expected, bool isShown = false) noexcept {
        StringBuilder<32> target(NetAllocator());
        CHECK(target.TryAppendFormat("{}", table.Host().ServerReplication()->Find(actor).Index()));
        StringBuilder<> text(NetAllocator());
        CHECK(table.Host().DescribeWhy(target.View(), connection, text));
        const bool isTold = text.View().Contains(expected);
        if (!isTold && isShown) {
            printf("%.*s", static_cast<int>(text.View().ByteCount()), text.View().Data());
        }

        return isTold;
    }

    // 아니면 글을 보여 준다.
    bool Tells(ObjectHandle actor, StringView expected) noexcept {
        return Says(actor, expected, true);
    }

    bool IsNear(ObjectHandle actor) noexcept {
        NetServerReplication& replication = *table.Host().ServerReplication();
        const NetObjectId id = replication.Find(actor);
        CHECK(!id.IsNull());
        return !id.IsNull() && replication.Interest().IsNear(LinkAt(table, 0), id.Index());
    }

    const NetConnection& Link() noexcept {
        const NetConnection* found =
            table.Host().ServerSession()->Endpoint().FindConnection(connection);
        CHECK(found != nullptr);
        return *found;
    }

    const NetStatBlock& HostStats() noexcept {
        return table.Host().ServerSession()->Endpoint().Stats().Host();
    }

    NetLinkCounts Counts() noexcept {
        return table.Host().ServerReplication()->LinkCounts(LinkAt(table, 0));
    }

    GameLogCounter logs{NetAllocator()};
    Table table;
    ObjectHandle controller;
    uint32 connection = 0;
    ObjectHandle near0;
    ObjectHandle nearAway;
    ObjectHandle nearSide;
};

} // namespace

// 볼 자리가 없으면 거리로 거르는 것이 오지 않고 접속자마다 한 번 알린다. 시작 자리를 정하면 온다.
TEST(NetHostViews_PlayersWithoutAPlaceAreTold) {
    Watched seat;
    seat.table.Run(LeaveFrames);
    CHECK((seat.Sees(false, false, false) && seat.logs.expected == 1));
    seat.StartAt(0.0);
    seat.table.Run(2);
    CHECK((seat.Sees(true, false, false) && seat.logs.expected == 1));
    // 다시 정하면 옮긴다. 떠난 자리의 것은 지연 뒤에 없어진다.
    seat.StartAt(Away);
    seat.table.Run(2);
    CHECK(seat.Sees(true, true, false));
    seat.table.Run(LeaveFrames);
    CHECK((seat.Sees(false, true, false) && seat.logs.expected == 1));
}

// 카메라가 보는 것과 조종하는 Pawn의 둘레가 함께 온다. 넘어가는 동안에는 떠나는 쪽도 남는다.
TEST(NetHostViews_CamerasAndPawnsBothCount) {
    Watched seat;
    const ObjectHandle pawn = seat.Body(0.0);
    seat.Possess(pawn);
    seat.table.Run(LeaveFrames);
    CHECK(seat.Sees(true, false, false));

    const ObjectHandle first = seat.Body(Side);
    seat.Look(first);
    seat.table.Run(2);
    CHECK(seat.Sees(true, false, true));
    const ObjectHandle second = seat.Body(Away);
    seat.Look(second, 1.0);
    seat.table.Run(2);
    // 1초 가운데 절반이 넘게 남았다. 떠남 지연보다 길다.
    CHECK(seat.Keeps(true, true, true, 30));
    seat.table.Run(30 + LeaveFrames);
    CHECK(seat.Sees(true, true, false));
    // 자기 Pawn으로 돌아온다.
    seat.Look(pawn);
    seat.table.Run(LeaveFrames);
    CHECK(seat.Sees(true, false, false));
    CHECK((seat.logs.warnings == 0 && seat.logs.errors == 0));
}

// 죽고 다시 태어나는 사이에 둘레가 없어지지 않는다. 더한 시점이 있어도 같다. 새 시작 자리를 정하면
// 그리로 간다. 앞과 같은 자리여도 그렇다.
TEST(NetHostViews_DeathKeepsTheSurroundings) {
    for (const bool added : {false, true}) {
        Watched seat;
        seat.StartAt(0.0);
        const ObjectHandle first = seat.Body(Away);
        seat.Possess(first);
        if (added) {
            REQUIRE(seat.table.Host().AddView(seat.connection, Vec3d(Side, 0.0, 0.0)));
        }

        seat.table.Run(LeaveFrames);
        CHECK(seat.Sees(false, true, added));
        REQUIRE(seat.Here().DestroyActor(first));
        CHECK(seat.Keeps(false, true, added, 2 * Second));
        // 값은 처음과 같다. 새로 정했다는 것이 뜻이다.
        seat.StartAt(0.0);
        seat.table.Run(LeaveFrames);
        CHECK(seat.Sees(true, false, added));
        seat.Possess(seat.Body(10.0));
        CHECK(seat.Keeps(true, false, added, LeaveFrames));
        CHECK((seat.logs.warnings == 0 && seat.logs.errors == 0));
    }
}

// 관전하던 것이 없어져도 다음 것을 고를 때까지 그 자리를 본다. 넘어가는 중에 없어져도, 앞서 정한
// 시작 자리가 있어도 같다.
TEST(NetHostViews_SpectatedActorsMayDie) {
    for (const bool blending : {false, true}) {
        Watched seat;
        seat.StartAt(0.0);
        const ObjectHandle first = seat.Body(Away);
        seat.Look(first);
        seat.table.Run(LeaveFrames);
        CHECK(seat.Sees(false, true, false));
        const ObjectHandle second = seat.Body(Side);
        if (blending) {
            seat.Look(second, 10.0);
            seat.table.Run(2);
            CHECK(seat.Sees(false, true, true));
        }

        REQUIRE(seat.Here().DestroyActor(first));
        if (blending) {
            // 떠나던 것만 없어졌다. 가던 곳은 계속 본다.
            seat.table.Run(LeaveFrames);
            CHECK(seat.Sees(false, false, true));
            continue;
        }

        CHECK(seat.Keeps(false, true, false, Second));
        seat.Look(second);
        seat.table.Run(LeaveFrames);
        CHECK(seat.Sees(false, false, true));
    }
}

// 게임이 더하는 시점의 규칙이다.
TEST(NetHostViews_GamesAddViews) {
    Watched seat;
    NetHost& host = seat.table.Host();
    World& world = seat.Here();
    const Vec3d side(Side, 0.0, 0.0);
    CHECK(host.AddView(seat.connection + 999, side).Error() == ErrorCode::NotFound);
    CHECK(host.AddView(seat.connection, ObjectHandle{}).Error() == ErrorCode::NotFound);
    const Vec3d lost(platform::PlatformMath::Infinity<double>(), 0.0, 0.0);
    CHECK(host.AddView(seat.connection, lost).Error() == ErrorCode::InvalidArgument);
    auto rootless = world.SpawnActor<Actor>();
    REQUIRE(rootless);
    CHECK(host.AddView(seat.connection, rootless.Value()).Error() == ErrorCode::InvalidArgument);
    // 더하면 넘치는 자리다.
    auto holder = world.SpawnActor<PlacedActor>();
    auto adrift = world.SpawnActor<PlacedActor>();
    REQUIRE((holder && adrift));
    AttachActor(world, adrift.Value(), RootOf(world, holder.Value()));
    MoveActor(world, holder.Value(), Vec3d(1.5e308, 0.0, 0.0));
    MoveActor(world, adrift.Value(), Vec3d(1.5e308, 0.0, 0.0));
    CHECK(host.AddView(seat.connection, adrift.Value()).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.DestroyActor(holder.Value()));
    CHECK(host.AddView(seat.connection, holder.Value()).Error() == ErrorCode::NotFound);

    const ObjectHandle camera = seat.Thing(0.0);
    auto watch = host.AddView(seat.connection, camera);
    REQUIRE((watch && !watch.Value().IsNull()));
    seat.table.Run(2);
    CHECK(seat.Sees(true, false, false));
    // actor를 따라간다.
    MoveActor(world, camera, Vec3d(Away, 0.0, 0.0));
    seat.table.Run(LeaveFrames);
    CHECK(seat.Sees(false, true, false));
    // 자리를 주면 거기 멈춘다.
    REQUIRE(host.SetView(watch.Value(), side));
    MoveActor(world, camera, Vec3d(0.0, 0.0, 0.0));
    seat.table.Run(LeaveFrames);
    CHECK(seat.Sees(false, false, true));
    CHECK(host.SetView(watch.Value(), lost).Error() == ErrorCode::InvalidArgument);
    CHECK(host.SetView(watch.Value(), rootless.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(host.SetView(watch.Value(), ObjectHandle{}).Error() == ErrorCode::NotFound);
    seat.table.Run(2);
    CHECK(seat.Sees(false, false, true));

    NetViewId more[NetMaxAddedViews];
    for (uint32 index = 1; index < NetMaxAddedViews; ++index) {
        auto next = host.AddView(seat.connection, camera);
        REQUIRE((next && !(next.Value() == watch.Value())));
        more[index] = next.Value();
    }

    CHECK(host.AddView(seat.connection, side).Error() == ErrorCode::CapacityExceeded);
    seat.table.Run(2);
    CHECK(seat.Sees(true, false, true));
    host.RemoveView(watch.Value());
    host.RemoveView(watch.Value());
    host.RemoveView(NetViewId{});
    CHECK(host.SetView(watch.Value(), side).Error() == ErrorCode::NotFound);
    seat.table.Run(LeaveFrames);
    CHECK(seat.Sees(true, false, false));
    // actor가 없어지면 시점도 없어지고 자리가 빈다.
    REQUIRE(world.DestroyActor(camera));
    seat.table.Run(LeaveFrames);
    CHECK(seat.Sees(false, false, false));
    for (uint32 index = 1; index < NetMaxAddedViews; ++index) {
        CHECK(host.SetView(more[index], side).Error() == ErrorCode::NotFound);
    }

    for (uint32 index = 0; index < NetMaxAddedViews; ++index) {
        REQUIRE(host.AddView(seat.connection, side));
    }

    CHECK(host.AddView(seat.connection, side).Error() == ErrorCode::CapacityExceeded);
    CHECK((seat.logs.warnings == 0 && seat.logs.errors == 0));
}

// 보는 것과 조종하는 것은 자기 반경 밖이어도 가깝다. 자기 PlayerController를 보는 것은 볼 대상이
// 없는 것이다.
TEST(NetHostViews_WatchedActorsAreAlwaysNear) {
    Watched seat;
    World& world = seat.Here();
    const ObjectHandle first = seat.Tiny(Away);
    const ObjectHandle second = seat.Tiny(Side);
    seat.Look(first);
    seat.table.Run(LeaveFrames);
    CHECK((seat.IsNear(first) && !seat.IsNear(second)));
    seat.Look(second, 10.0);
    seat.table.Run(LeaveFrames);
    CHECK((seat.IsNear(first) && seat.IsNear(second)));

    // 루트를 잃은 Pawn은 시점이 되지 않고 마지막 자리에 있다. 소유하지도 않았다.
    const ObjectHandle pawn = seat.Tiny(0.0);
    seat.Possess(pawn);
    REQUIRE(world.With<Actor>(pawn, [](Actor& value) noexcept { return value.SetOwner({}); }));
    seat.Look(second);
    seat.table.Run(LeaveFrames);
    CHECK((seat.IsNear(pawn) && seat.IsNear(second) && !seat.IsNear(first)));
    REQUIRE(
        world.With<Actor>(pawn, [](Actor& value) noexcept { return value.SetRootComponent({}); }));
    seat.table.Run(LeaveFrames);
    CHECK((seat.IsNear(pawn) && seat.IsNear(second)));
    CHECK((seat.logs.warnings == 0 && seat.logs.errors == 0));
}

// Controller를 보면 그 Pawn의 눈이다. Pawn에 루트가 없으면 볼 자리가 없다. 자기 PlayerController를
// 보는 것은 볼 대상이 없다는 뜻이라 Pawn의 자리만 센다.
TEST(NetHostViews_ControllersLendTheirPawnsEyes) {
    Watched seat;
    World& world = seat.Here();
    NetHost& host = seat.table.Host();
    CHECK(host.AddView(seat.connection, seat.controller).Error() == ErrorCode::InvalidArgument);
    auto bodiless = world.SpawnActor<PlayedPawn>();
    REQUIRE(bodiless);
    seat.Possess(bodiless.Value());
    seat.Look(seat.controller);
    seat.table.Run(LeaveFrames);
    CHECK(seat.Sees(false, false, false));
    CHECK(host.AddView(seat.connection, seat.controller).Error() == ErrorCode::InvalidArgument);

    // 눈높이에만 닿는 것이다.
    const ObjectHandle hat = seat.Thing(Away);
    MoveActor(world, hat, Vec3d(Away, 0.0, static_cast<double>(Pawn::DefaultBaseEyeHeight)));
    WriteCullDistance(world, hat, 10.0f);
    seat.Possess(seat.Body(Away));
    seat.Look(seat.controller);
    seat.table.Run(LeaveFrames);
    CHECK((seat.Sees(false, true, false) && !seat.IsNear(hat)));
    REQUIRE(host.AddView(seat.connection, seat.controller));
    seat.table.Run(2);
    CHECK((seat.Sees(false, true, false) && seat.IsNear(hat)));
    CHECK((seat.logs.warnings == 0 && seat.logs.errors == 0));
}

// 앞 World와 나간 접속자의 시점은 남지 않는다. 옛 번호가 새 시점을 가리키지 않는다.
TEST(NetHostViews_ViewsEndWithTheirWorld) {
    Watched seat;
    NetHost& host = seat.table.Host();
    const Vec3d zero(0.0, 0.0, 0.0);
    auto old = host.AddView(seat.connection, zero);
    REQUIRE(old);
    seat.table.peers[0].session.Disconnect();
    REQUIRE(seat.table.RunUntil([&]() noexcept { return host.PlayerCount() == 0; }));
    CHECK(host.SetView(old.Value(), zero).Error() == ErrorCode::NotFound);
    CHECK(host.AddView(seat.connection, zero).Error() == ErrorCode::NotFound);

    // 같은 연결 번호를 받은 다음 사람에게는 아무것도 없다.
    seat.Join(1);
    seat.table.Run(2);
    CHECK(seat.Sees(false, false, false));
    auto second = host.AddView(seat.connection, zero);
    REQUIRE((second && second.Value().value > old.Value().value));

    REQUIRE(seat.table.Open("Harbor"));
    CHECK(host.SetView(second.Value(), zero).Error() == ErrorCode::NotFound);
    REQUIRE(seat.table.RunUntil([&]() noexcept { return seat.table.peers[1].closed == 1; }));
    seat.Join(2);
    seat.near0 = seat.Thing(0.0);
    seat.nearAway = seat.Thing(Away);
    seat.nearSide = seat.Thing(Side);
    seat.table.Run(2);
    CHECK(seat.Sees(false, false, false));
    auto third = host.AddView(seat.connection, zero);
    REQUIRE((third && third.Value().value > second.Value().value));
    CHECK(host.SetView(second.Value(), zero).Error() == ErrorCode::NotFound);
    seat.table.Run(2);
    CHECK(seat.Sees(true, false, false));
    CHECK(seat.logs.errors == 0);
}

// 서버의 World가 없으면 시점을 더할 수 없다.
TEST(NetHostViews_ClientsHaveNoViews) {
    Table table(NetMode::Client);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    CHECK(host.AddView(1, Vec3d()).Error() == ErrorCode::NotReady);
    CHECK(host.AddView(1, ObjectHandle{}).Error() == ErrorCode::NotReady);
    CHECK(host.SetView(NetViewId{1}, Vec3d()).Error() == ErrorCode::NotReady);
    CHECK(host.SetView(NetViewId{1}, ObjectHandle{}).Error() == ErrorCode::NotReady);
    host.RemoveView(NetViewId{1});
}

// 조종하는 Pawn이 딛고 선 것은 멀어도 온다. 보는 대상이 탄 것도 온다.
TEST(NetHostViews_WhatThePlayerStandsOnIsPinned) {
    Watched seat;
    World& world = seat.Here();
    // 갑판은 배의 원점에서 멀다. 반경에 크기를 더하지 않은 배다.
    const ObjectHandle ship = seat.Thing(-20'000.0);
    const ObjectHandle deck = ArmOf(world, ship);
    MoveComponent(world, deck, Vec3d(20'000.0, 0.0, 0.0));
    const ObjectHandle pawn = seat.Body(0.0);
    seat.Possess(pawn);
    seat.table.Run(LeaveFrames);
    CHECK(!seat.Sees(ship));
    const auto stand = [&](ObjectHandle on) noexcept {
        REQUIRE(
            world.With<PlayedPawn>(pawn, [on](PlayedPawn& value) noexcept { value.base = on; }));
    };
    stand(deck);
    seat.table.Run(2);
    CHECK((seat.Sees(ship) && seat.IsNear(ship)));
    CHECK(seat.Sees(true, false, false));
    seat.table.Run(Second);
    CHECK(seat.Sees(ship));
    stand({});
    seat.table.Run(LeaveFrames);
    CHECK(!seat.Sees(ship));
}

// net.why가 시점마다 어디서 왔는지와 고정한 까닭을 말한다.
TEST(NetHostViews_WhyNamesWhereViewsComeFrom) {
    Watched seat;
    NetHost& host = seat.table.Host();
    CHECK(!seat.Says(seat.near0, "  view 0"));
    CHECK(seat.Tells(seat.near0, "too far: this connection looks at nothing"));
    seat.StartAt(10.0);
    seat.table.Run(2);
    CHECK(seat.Tells(seat.near0,
                     "  view 0       (10, 0, 0) from PlayerController::StreamingOrigin\n"));
    const ObjectHandle pawn = seat.Body(0.0);
    seat.Possess(pawn);
    seat.table.Run(LeaveFrames);
    CHECK(seat.Tells(seat.near0, "from the view target of its camera\n"));
    const ObjectHandle first = seat.Tiny(Side);
    seat.Look(first);
    seat.table.Run(LeaveFrames);
    CHECK(seat.Tells(seat.near0, "from the view target of its camera\n  view 1       (0, 0, "));
    CHECK(seat.Tells(seat.near0, "from the pawn it plays\n"));
    CHECK(seat.Tells(first, " is the view target of its camera\n"));
    CHECK(seat.Tells(first, "  => in scope: pinned as #"));
    const ObjectHandle second = seat.Tiny(Away);
    seat.Look(second, 10.0);
    seat.table.Run(2);
    CHECK(seat.Tells(first, " is the view target its camera is leaving\n"));
    CHECK(seat.Tells(first, "from the view target its camera is leaving\n"));
    CHECK(seat.Tells(second, " is the view target of its camera\n"));
    REQUIRE(host.AddView(seat.connection, Vec3d(3.0, -4.0, 5.0)));
    seat.table.Run(2);
    CHECK(seat.Tells(seat.near0, "(3, -4, 5) from NetHost::AddView\n"));

    // 언제나 받는 것은 시점과 상관이 없다.
    const ObjectHandle ship = seat.Thing(-20'000.0);
    CHECK(seat.Here().With<PlayedPawn>(
        pawn, [&](PlayedPawn& value) noexcept { value.base = RootOf(seat.Here(), ship); }));
    seat.table.Run(2);
    CHECK(seat.Tells(ship, " is the actor its pawn stands on\n"));
    WriteFilter(seat.Here(), ship, NetFilterKind::Always);
    seat.table.Run(2);
    CHECK(seat.Tells(ship, "  => in scope: every connection receives it\n"));
    CHECK(!seat.Says(ship, " from "));
}

// 조종하던 Pawn이 없어지면 PlayerController가 적어 둔 놓은 자리고, 관전하던 것이 없어지면
// 마지막으로 본 자리다.
TEST(NetHostViews_WhyNamesTheLastPlace) {
    for (const bool plays : {true, false}) {
        Watched seat;
        const ObjectHandle actor = seat.Body(Away);
        if (plays) {
            seat.Possess(actor);
        } else {
            seat.Look(actor);
        }

        seat.table.Run(LeaveFrames);
        CHECK(seat.Tells(seat.nearAway, "from the view target of its camera\n"));
        REQUIRE(seat.Here().DestroyActor(actor));
        seat.table.Run(5);
        CHECK(seat.Tells(seat.nearAway,
                         plays ? "from PlayerController::StreamingOrigin\n"
                               : "from where it looked last; it has no pawn or view target\n"));
        CHECK(seat.Tells(seat.nearAway, "  => in scope: "));
    }
}

// 설정은 도는 동안에도 다음 송신부터 쓴다. CVar가 있으면 그 값이다.
TEST(NetHostViews_SettingsReachTheServer) {
    for (const bool console : {false, true}) {
        SettingsTable settings;
        NetReplicationSettings given;
        given.interest.leaveDelayMs = 2'000;
        Watched seat(given, console ? &settings.fixture.Context() : nullptr);
        if (console) {
            settings.Set("net.interest.leave_delay_ms", "2000");
        }

        seat.StartAt(0.0);
        seat.table.Run(LeaveFrames);
        REQUIRE(seat.Sees(true, false, false));
        seat.StartAt(Away);
        seat.table.Run(100);
        CHECK(seat.Sees(true, true, false));
        seat.table.Run(LeaveFrames);
        CHECK(seat.Sees(false, true, false));
        if (!console) {
            continue;
        }

        settings.Set("net.interest.leave_delay_ms", "0");
        settings.Set("net.interest.refine_ms", "0");
        settings.Set("net.interest.cell_size", "1000");
        settings.Set("net.interest.cell_wait_ms", "250");
        seat.table.Run(2);
        CHECK(seat.Sees(false, true, false));
        seat.StartAt(0.0);
        seat.table.Run(4);
        CHECK(seat.Sees(true, false, false));
        const NetInterestSettings now = NetReplicationSetting().interest;
        CHECK((now.cellSize == 1'000.0 && now.refineMs == 0 && now.leaveDelayMs == 0));
        CHECK(now.cellWaitMs == 250);
        CHECK(seat.table.Host().ServerReplication()->Interest().CellWaitMs() == 250);
    }
}

// 접속자가 조종하는 것과 카메라가 보는 것, 자기 PlayerController와 PlayerState, GameState가 먼저다.
TEST(NetHostViews_WhatThePlayerNeedsGoesFirst) {
    Watched seat;
    NetServerReplication& replication = *seat.table.Host().ServerReplication();
    const uint32 link = LinkAt(seat.table, 0);
    const auto isFirst = [&](ObjectHandle actor) noexcept {
        const NetObjectId id = replication.Find(actor);
        CHECK(!id.IsNull());
        return replication.IsRequiredFor(link, id);
    };
    CHECK(isFirst(seat.controller));
    CHECK(isFirst(player::StateOf(seat.Here(), seat.controller)));
    CHECK(isFirst(seat.Here().GetSubsystem<GameplayWorldSubsystem>()->GameStateHandle()));
    seat.StartAt(0.0);
    seat.table.Run(2);
    CHECK(!isFirst(seat.near0));

    const ObjectHandle pawn = seat.Body(0.0);
    CHECK(seat.Here().With<Actor>(pawn,
                                  [](Actor& value) noexcept { return value.SetReplicated(true); }));
    seat.table.Run(2);
    CHECK(!isFirst(pawn));
    seat.Possess(pawn);
    seat.table.Run(2);
    CHECK(isFirst(pawn));
    // 카메라가 옮겨 가는 동안에는 둘 다다.
    seat.Look(seat.near0);
    seat.table.Run(2);
    CHECK((isFirst(seat.near0) && isFirst(pawn)));
    seat.Look(seat.nearSide, 0.5);
    seat.table.Run(2);
    CHECK((isFirst(seat.near0) && isFirst(seat.nearSide)));
    seat.table.Run(60);
    CHECK((!isFirst(seat.near0) && isFirst(seat.nearSide)));
}

// 다른 플레이어의 PlayerController를 본다. 주인만 받는 것이므로 그 Pawn을 보는 것으로 친다.
TEST(NetHostViews_WatchingAnotherPlayerWatchesTheirPawn) {
    Watched seat;
    PeerClient& peer = seat.table.Join(1);
    REQUIRE(seat.table.RunUntil([&]() noexcept { return peer.started == 1; }));
    const ObjectHandle other = ControllerAt(seat.table, 1);
    NetServerReplication& replication = *seat.table.Host().ServerReplication();
    const uint32 link = LinkAt(seat.table, 0);
    // 그 눈에서 재면 반경 밖이다. 고정되어야 남는다.
    const ObjectHandle pawn = seat.Tiny(Away);
    CHECK(seat.Here().With<PlayerController>(
        other, [&](PlayerController& value) noexcept { return value.Possess(pawn); }));
    seat.table.Run(2);
    const usize warnings = seat.logs.warnings;
    seat.Look(other);
    seat.table.Run(LeaveFrames);
    CHECK(replication.IsRequiredFor(link, replication.Find(pawn)));
    CHECK((seat.IsNear(pawn) && seat.Sees(false, true, false)));
    CHECK(!replication.IsRequiredFor(link, replication.Find(other)));
    CHECK(replication.RecordState(link, replication.Find(pawn)) == NetRecordState::Present);
    CHECK(replication.RecordState(link, replication.Find(other)) == NetRecordState::None);
    CHECK((seat.logs.warnings == warnings && seat.logs.errors == 0));
}

// 보내는 간격의 설정도 다음 송신부터 쓴다. CVar가 있으면 그 값이다.
TEST(NetHostViews_SendSettingsReachTheServer) {
    for (const bool console : {false, true}) {
        SettingsTable settings;
        NetReplicationSettings given;
        given.send.intervals[0] = 60;
        Watched seat(given, console ? &settings.fixture.Context() : nullptr);
        if (console) {
            settings.Set("net.lod.near_interval", "60");
        }

        seat.StartAt(0.0);
        seat.table.Run(20);
        NetServerReplication& replication = *seat.table.Host().ServerReplication();
        const NetObjectId id = replication.Find(seat.near0);
        const uint32 link = LinkAt(seat.table, 0);
        const auto countSent = [&](uint32 frames) noexcept {
            uint32 sent = 0;
            uint32 last = replication.SentRevision(link, id);
            for (uint32 frame = 0; frame < frames; ++frame) {
                MoveActor(seat.Here(), seat.near0, Vec3d(1.0 + frame % 7, 0.0, 0.0));
                seat.table.Step();
                const uint32 now = replication.SentRevision(link, id);
                sent += now != last ? 1 : 0;
                last = now;
            }

            return sent;
        };
        const uint32 slow = countSent(120);
        CHECK((slow >= 1 && slow <= 3));
        if (!console) {
            continue;
        }

        settings.Set("net.lod.near_interval", "1");
        CHECK(countSent(60) >= 50);
        settings.Set("net.lod.near", "0.25");
        settings.Set("net.lod.mid", "0.5");
        settings.Set("net.lod.mid_interval", "3");
        settings.Set("net.lod.far_interval", "9");
        settings.Set("net.priority.create_boost", "4");
        settings.Set("net.priority.rpc_boost", "5");
        settings.Set("net.priority.starve_ticks", "6");
        const NetSendSettings now = NetReplicationSetting().send;
        CHECK((now.nearShare == 0.25 && now.midShare == 0.5 && now.intervals[0] == 1));
        CHECK((now.intervals[1] == 3 && now.intervals[2] == 9 && now.createBoost == 4.0));
        CHECK((now.rpcBoost == 5.0 && now.starvePasses == 6));
    }
}

// 연결마다의 수는 복제가 센 것과 같고, 쌓이는 것은 한 번씩만 더한다(7.31절).
TEST(NetHostViews_StatsFollowTheScope) {
    SettingsTable settings;
    settings.Set("net.rate.max", "8000");
    settings.Set("net.rate.min", "8000");
    settings.Set("net.lod.far_interval", "15"); // 패킷 사이의 패스보다 길어 차례가 아닌 것이 있다
    Watched seat({}, &settings.fixture.Context());
    Array<ObjectHandle> things(NetAllocator());
    for (uint32 count = 0; count < 60; ++count) {
        CHECK(things.TryPushBack(seat.Thing(900.0)));
    }

    seat.table.Run(5); // 등록하면서 든 것은 세지 않는다
    seat.StartAt(0.0);
    uint32 unsent = 0;
    const auto agrees = [&]() noexcept {
        const NetStatBlock& stats = seat.Link().Stats();
        const NetLinkCounts counts = seat.Counts();
        unsent = counts.unsentPasses > unsent ? counts.unsentPasses : unsent;
        return stats.Value(StatInterestScopeSize) == counts.scope &&
               stats.Value(StatInterestLeavePending) == counts.leaving &&
               stats.Value(StatPriorityUnsentPasses) == counts.unsentPasses &&
               stats.Value(StatPriorityPending) == counts.pending &&
               stats.Value(StatPriorityStarved) == counts.starved &&
               stats.Value(StatPriorityMaxWait) == counts.longestWait &&
               stats.Total(StatInterestEntered) == counts.entered &&
               stats.Total(StatInterestLeft) == counts.left &&
               stats.Total(StatPriorityDeferred) == counts.deferred &&
               stats.Total(StatLodSkipped) == counts.skipped;
    };
    double waited = 0.0;
    double leaving = 0.0;
    for (uint32 frame = 0; frame < 4 * LeaveFrames; ++frame) {
        for (const ObjectHandle thing : things) {
            MoveActor(seat.Here(), thing, Vec3d(900.0 + frame % 7, 0.0, 0.0));
        }

        // 가운데서 한 번 떠난다.
        if (frame == 2 * LeaveFrames) {
            seat.StartAt(Away);
        }

        seat.table.Step();
        CHECK(agrees());
        const NetStatBlock& stats = seat.Link().Stats();
        waited = math::Max(waited, stats.Value(StatPriorityMaxWait));
        leaving = math::Max(leaving, stats.Value(StatInterestLeavePending));
        if (frame == 2 * LeaveFrames - 1) {
            CHECK(stats.Value(StatInterestScopeSize) >= 61.0);
        }
    }

    const NetStatBlock& stats = seat.Link().Stats();
    CHECK((unsent >= 1 && waited >= 2.0 && leaving >= 60.0));
    CHECK((stats.Total(StatInterestEntered) >= 61 && stats.Total(StatInterestLeft) >= 61));
    CHECK((stats.Total(StatPriorityDeferred) >= 1 && stats.Total(StatLodSkipped) >= 60));
    const NetStatBlock& host = seat.HostStats();
    CHECK((host.Total(StatInterestFull) >= 1 && host.Total(StatInterestCandidates) >= 61));
    CHECK(host.Total(StatInterestInstant) >= 1);
    // 처음 놓은 것도, 한 칸 안에서 움직인 것도 옮긴 것이 아니다.
    CHECK(host.Total(StatInterestCellMoves) == 0);
    MoveActor(seat.Here(), things[0], Vec3d(2.0 * Away, 0.0, 0.0));
    seat.table.Run(2);
    CHECK(host.Total(StatInterestCellMoves) == 1);
}

// World를 떠나면 앞 World의 것이 남지 않는다. 쌓인 것은 남는다. 연결의 것은 접속과 함께 없어진다.
TEST(NetHostViews_StatsLeaveTheWorld) {
    Watched seat;
    seat.logs.expectedText = "";
    seat.StartAt(0.0);
    // 자리를 모르면 모두에게 간다.
    auto placeless = seat.Here().SpawnActor<PlayedPawn>();
    REQUIRE(placeless);
    WriteFilter(seat.Here(), placeless.Value(), NetFilterKind::Spatial);
    seat.table.Run(LeaveFrames);
    const NetStatBlock& host = seat.HostStats();
    CHECK(host.Value(StatInterestEverywhere) == 1.0);
    CHECK(seat.Link().Stats().Value(StatInterestScopeSize) >= 2.0);
    const uint64 full = host.Total(StatInterestFull);
    REQUIRE((full >= 1 && seat.Sees(true, false, false) && seat.Sees(placeless.Value())));

    REQUIRE(seat.table.Open("Harbor"));
    seat.table.Run(5);
    CHECK((host.Value(StatInterestEverywhere) == 0.0 && host.Total(StatInterestFull) >= full));
}

// 많은 것이 한꺼번에 들고 나면 연결의 이벤트 이력에 남는다. 적은 것은 남지 않는다.
TEST(NetHostViews_CrowdsAreNotedOnce) {
    Watched seat;
    for (uint32 count = 0; count < 120; ++count) {
        (void)seat.Thing(Away);
    }

    const auto notes = [&]() noexcept {
        const NetConnectionEventLog& events = seat.Link().Events();
        uint32 count = 0;
        for (uint32 index = 0; index < events.Count(); ++index) {
            count += events.At(index).kind == NetConnectionEventKind::ScopeChanged ? 1 : 0;
        }

        return count;
    };
    const auto isLast = [&](bool entered) noexcept {
        const NetConnectionEventLog& events = seat.Link().Events();
        for (uint32 index = events.Count(); index-- > 0;) {
            const NetConnectionEvent& event = events.At(index);
            if (event.kind == NetConnectionEventKind::ScopeChanged) {
                // 반대쪽의 하나는 떠남 지연 때문에 다른 때에 셀 수 있다.
                return (entered ? event.first : event.second) == 121 &&
                       (entered ? event.second : event.first) <= 1;
            }
        }

        return false;
    };
    seat.StartAt(Side);
    seat.table.Run(2 * Second);
    CHECK((notes() == 0 && seat.Sees(false, false, true)));
    seat.StartAt(Away);
    seat.table.Run(2 * Second);
    CHECK((notes() == 1 && isLast(true) && seat.Sees(false, true, false)));
    seat.StartAt(Side);
    seat.table.Run(2 * Second);
    CHECK((seat.Sees(false, false, true) && notes() == 2 && isLast(false)));
    seat.table.Run(2 * Second);
    CHECK(notes() == 2);
}

} // namespace rocks::net::test::net_host_views_tests_file
