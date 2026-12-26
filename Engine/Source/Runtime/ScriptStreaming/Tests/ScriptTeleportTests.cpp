#include "ScriptStreamingTestSupport.h"

#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>

// `Actor.Teleport` 시험이다(Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.3절).
using namespace rocks;
using namespace rocks::test::script_streaming;
namespace script_teleport_tests_file {

namespace {

// 시험이 준 본문이 떠나는 일이다. Outcome은 결과 코드, Other는 두 번째 결과다.
constexpr StringView ProgramHead = R"(event Actor.Depart();

fn CodeOf(error: Error?): int {
    if (error == null) { return 0; }
    if (error == Error.InvalidArgument) { return 1; }
    if (error == Error.LoadFailed) { return 2; }
    if (error == Error.NotAuthority) { return 3; }
    if (error == Error.Failed) { return 4; }
    return 9;
}

fn FlagOf(value: bool): int {
    if (value) { return 1; }
    return 0;
}

class Traveler : Actor {
    @edit var Target: Actor? = null;
    var Outcome: int = -1;
    var Other: int = -1;
    var Halfway: float = -1.0;

)";
constexpr StringView ProgramEntry = R"(
    on Start() { emit this.Depart(); }

    @skipWhileBusy
    on this.Depart() {
)";
constexpr StringView ProgramTail = R"(
    }
}
)";

// 둘째 셀 자리로 간다.
constexpr StringView GoToSecondCell = R"(
        let result = await Teleport(vec3(10000.0, 0.0, 50.0), Rotator(Yaw: 90.0));
        Outcome = CodeOf(result.Error);
)";

constexpr TypeId TravelerType{0, 0xD01};
constexpr Guid OutcomeId{0, 0xD12};
constexpr Guid OtherId{0, 0xD13};
constexpr Guid HalfwayId{0, 0xD14};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Traveler", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Traveler.Target", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Traveler.Outcome", "id": "00000000000000000000000000000d12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Traveler.Other", "id": "00000000000000000000000000000d13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Traveler.Halfway", "id": "00000000000000000000000000000d14", "aliases": [], "retired": false }
] })json";

constexpr double BoxHalf = 10.0;
constexpr double WallHalf = 50.0;
constexpr double WallTall = 500.0;
constexpr double SpotTolerance = 0.5; // cm

const StreamingProgram Program{ProgramHead, ProgramEntry, ProgramTail, Manifest, TravelerType};

struct TeleportScene : public ScriptStreamingScene {
    explicit TeleportScene(StringView body, SceneOptions options = {.cells = 2},
                           bool physics = false) noexcept
        : ScriptStreamingScene(Program, body, options, false, physics) {
    }

    // owner의 뿌리에 막는 상자를 붙인다.
    bool AddBox(ObjectHandle owner, const Vec3d& halfExtent) noexcept {
        auto root = World().With<Actor>(
            owner, [](const Actor& value) noexcept { return value.RootComponent(); });
        auto box = World().AddComponent<BoxComponent>(owner);
        return root && box &&
               World()
                   .With<BoxComponent>(box.Value(),
                                       [&](BoxComponent& value) noexcept -> Result<void> {
                                           (void)value.SetBoxExtent(halfExtent);
                                           (void)value.SetCollisionResponseToAllChannels(
                                               CollisionResponse::Block);
                                           return value.AttachTo(root.Value());
                                       })
                   .IsOk();
    }

    // x가 face인 면에서 toward(±1) 쪽으로 뻗은 큰 벽을 세운다.
    bool AddWall(double face, double toward) noexcept {
        const ObjectHandle wall = SpawnRooted(TypeIdOf<Actor>(), ComponentMobility::Movable);
        return !wall.IsNull() &&
               World()
                   .With<Actor>(wall,
                                [&](Actor& value) noexcept {
                                    return value.SetActorLocation(
                                        Vec3d(face + toward * WallHalf, 0.0, 0.0));
                                })
                   .IsOk() &&
               AddBox(wall, Vec3d(WallHalf, WallTall, WallTall));
    }
};

const Vec3d SecondCellPlace(CellSpacing, 0.0, 50.0);

} // namespace

// 목적지 셀이 World에 들어올 때까지 제자리에서 기다리고, 옮긴 프레임에 스크립트가 이어진다. 옮긴
// 뒤에는 플레이어 소스가 따라올 때까지 목적지 셀을 붙든다.
TEST(ScriptTeleport_WaitsForDestinationCells) {
    Logs logs;
    TeleportScene test(GoToSecondCell);
    REQUIRE(test.ready && test.Spawn());
    StreamingScene& scene = *test.scene;
    scene.control.instant = false;
    scene.control.cells[0].ready = true;
    REQUIRE(scene.Frames(SettleFrames));
    // 소스는 목적지를 읽게 하지만 셀이 준비되지 않았다.
    CHECK(scene.StateOf(1) == StreamingCellState::Loading);
    CHECK(test.bridge.SourceCount() == 1 && test.bridge.RequestCount() == 1);
    CHECK(test.Int(OutcomeId) == CodePending);
    CHECK(test.LocationOf(test.actor) == Vec3d::Zero());

    scene.control.cells[1].ready = true;
    uint32 frames = 0;
    while (scene.StateOf(1) != StreamingCellState::Activated && frames < SettleFrames) {
        REQUIRE(scene.Frame());
        ++frames;
    }

    // 셀은 프레임 끝에 들어온다. 옮기는 것은 다음 프레임의 재개 단계다.
    REQUIRE(scene.StateOf(1) == StreamingCellState::Activated);
    CHECK(test.Int(OutcomeId) == CodePending);
    CHECK(test.LocationOf(test.actor) == Vec3d::Zero());
    REQUIRE(scene.Frame());
    CHECK(test.Int(OutcomeId) == CodeNone);
    CHECK(test.LocationOf(test.actor) == SecondCellPlace);
    auto yaw = test.World().With<Actor>(
        test.actor, [](const Actor& actor) noexcept { return actor.ActorRotation().yaw; });
    CHECK(yaw && yaw.Value() > 89.999 && yaw.Value() < 90.001);
    CHECK(test.bridge.RequestCount() == 0);

    // 플레이어 소스가 이번 프레임에 따라왔다. 셀은 한 번도 내려가지 않는다.
    scene.MoveTo(1);
    const uint32 starts = scene.control.cells[1].starts;
    for (uint32 frame = 0; frame < SettleFrames; ++frame) {
        REQUIRE(scene.Frame());
        CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    }

    CHECK(scene.control.cells[1].starts == starts);
    CHECK(test.bridge.SourceCount() == 0);
    CHECK(test.Faults() == 0 && logs.Warnings() == 0);
}

// 따라오는 소스가 없으면 넘겨주는 프레임 뒤에 목적지 셀이 내려간다.
TEST(ScriptTeleport_HandoverEnds) {
    TeleportScene test(GoToSecondCell);
    REQUIRE(test.ready && test.Spawn());
    StreamingScene& scene = *test.scene;
    REQUIRE(scene.Frames(SettleFrames * 2));
    CHECK(test.Int(OutcomeId) == CodeNone);
    CHECK(test.bridge.SourceCount() == 0);
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
}

// 멈춘 World는 셀을 고르지 않으므로 넘겨주는 프레임을 세지 않는다.
TEST(ScriptTeleport_PauseKeepsHandover) {
    TeleportScene test(GoToSecondCell);
    REQUIRE(test.ready && test.Spawn());
    StreamingScene& scene = *test.scene;
    for (uint32 frame = 0; test.Int(OutcomeId) == CodePending && frame < SettleFrames * 2;
         ++frame) {
        REQUIRE(scene.Frame());
    }

    REQUIRE(test.Int(OutcomeId) == CodeNone && test.bridge.SourceCount() == 1);
    test.World().SetPaused(true);
    REQUIRE(scene.Frames(SettleFrames));
    CHECK(test.bridge.SourceCount() == 1);
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);

    // 다시 돌 때 플레이어 소스가 와 있으면 셀은 내려가지 않는다.
    scene.MoveTo(1);
    test.World().SetPaused(false);
    for (uint32 frame = 0; frame < SettleFrames; ++frame) {
        REQUIRE(scene.Frame());
        CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    }

    CHECK(test.bridge.SourceCount() == 0);
    CHECK(test.Faults() == 0);
}

// 스트리밍하지 않는 맵에서는 부른 자리에서 옮기고 소스를 내지 않는다.
TEST(ScriptTeleport_MovesAtOnceWithoutStreaming) {
    TeleportScene test(R"(
        let request = Teleport(vec3(10000.0, 0.0, 50.0), Rotator(Yaw: 90.0));
        Other = FlagOf(request.IsDone);
        let result = await request;
        Outcome = CodeOf(result.Error);
)",
                       {.cells = 1, .streaming = false});
    REQUIRE(test.ready && test.Spawn());
    REQUIRE(test.scene->Frames(2));
    CHECK(test.Int(OtherId) == 1);
    CHECK(test.Int(OutcomeId) == CodeNone);
    CHECK(test.LocationOf(test.actor) == SecondCellPlace);
    CHECK(test.bridge.SourceCount() == 0 && test.Faults() == 0);
}

// 목적지 셀을 읽지 못하면 제자리에 남고 `LoadFailed`다. 진행률은 이른 셀의 비율이다.
TEST(ScriptTeleport_FailedCellKeepsActorInPlace) {
    Logs logs;
    TeleportScene test(R"(
        let request = Teleport(vec3(10000.0, 0.0, 50.0), Rotator());
        while (!request.IsDone) {
            Halfway = request.Progress;
            await NextTick();
        }
        let result = await request;
        Outcome = CodeOf(result.Error);
)",
                       {.cells = 3, .split = 1});
    REQUIRE(test.ready && test.Spawn());
    StreamingScene& scene = *test.scene;
    scene.control.instant = false;
    // 읽기를 시작할 때 준비 표시가 지워지므로 두 셀이 시작한 뒤에 켠다.
    REQUIRE(scene.Frames(SettleFrames));
    CHECK(test.Number(HalfwayId) == 0.0);
    scene.control.cells[1].ready = true;
    REQUIRE(scene.Frames(SettleFrames));
    CHECK(test.Int(OutcomeId) == CodePending);
    CHECK(test.Number(HalfwayId) == 0.5);

    scene.control.cells[2].ready = true;
    scene.control.cells[2].error = ErrorCode::CorruptData;
    REQUIRE(scene.Frames(SettleFrames));
    CHECK(test.Int(OutcomeId) == CodeLoadFailed);
    CHECK(test.LocationOf(test.actor) == Vec3d::Zero());
    CHECK(test.bridge.SourceCount() == 0);
    CHECK(logs.Contains("streaming cell(s) could not be loaded"));
    CHECK(test.Faults() == 0);
}

// 같은 Actor를 다시 옮기면 앞 요청은 실패로 끝나고 나중 자리로 간다.
TEST(ScriptTeleport_SecondCallReplacesFirst) {
    TeleportScene test(R"(
        let first = Teleport(vec3(20000.0, 0.0, 0.0), Rotator());
        let second = Teleport(vec3(10000.0, 0.0, 50.0), Rotator());
        let before = await first;
        Other = CodeOf(before.Error);
        let after = await second;
        Outcome = CodeOf(after.Error);
)",
                       {.cells = 3});
    REQUIRE(test.ready && test.Spawn());
    REQUIRE(test.scene->Frames(SettleFrames));
    CHECK(test.Int(OtherId) == CodeFailed);
    CHECK(test.Int(OutcomeId) == CodeNone);
    CHECK(test.LocationOf(test.actor) == SecondCellPlace);
    CHECK(test.Faults() == 0);
}

// 다른 실행이 이미 기다리는 요청을 바꿔도 그 실행은 깨어난다.
TEST(ScriptTeleport_ReplacedWaiterWakes) {
    TeleportScene test(R"(
        Run();
        await NextTick();
        let result = await Teleport(vec3(10000.0, 0.0, 50.0), Rotator());
        Outcome = CodeOf(result.Error);
    }

    fn Run() { Launch(First()); }

    async fn First() {
        let result = await Teleport(vec3(20000.0, 0.0, 0.0), Rotator());
        Other = CodeOf(result.Error);
)",
                       {.cells = 3});
    REQUIRE(test.ready && test.Spawn());
    test.scene->control.instant = false;
    REQUIRE(test.scene->Frames(SettleFrames));
    CHECK(test.Int(OtherId) == CodeFailed);
    CHECK(test.Int(OutcomeId) == CodePending);
    test.scene->control.cells[1].ready = true;
    REQUIRE(test.scene->Frames(SettleFrames));
    CHECK(test.Int(OutcomeId) == CodeNone);
    CHECK(test.Faults() == 0);
}

// 요청 handle을 놓으면 옮기지 않는다.
TEST(ScriptTeleport_DroppedRequestDoesNotMove) {
    TeleportScene test(R"(
        if (Target == null) {
            let request = Teleport(vec3(10000.0, 0.0, 50.0), Rotator());
            await NextTick();
            Other = FlagOf(request.IsDone);
        }
        await NextTick();
        Outcome = 0;
)");
    REQUIRE(test.ready && test.Spawn());
    test.scene->control.instant = false;
    test.scene->control.cells[0].ready = true;
    REQUIRE(test.scene->Frames(SettleFrames));
    CHECK(test.Int(OtherId) == 0 && test.Int(OutcomeId) == 0);
    CHECK(test.bridge.RequestCount() == 0 && test.bridge.SourceCount() == 0);
    CHECK(test.scene->control.cells[1].cancels == 1);
    CHECK(test.LocationOf(test.actor) == Vec3d::Zero());
    CHECK(test.Faults() == 0);
}

// 기다리는 동안 옮길 Actor가 사라지면 요청이 끝난다. 부른 Actor가 사라지면 실행과 함께 거둔다.
TEST(ScriptTeleport_DestroyedActorEndsRequest) {
    TeleportScene test(R"(
        if (let cart = Target) {
            let result = await cart.Teleport(vec3(10000.0, 0.0, 50.0), Rotator());
            Outcome = CodeOf(result.Error);
        }
        let own = await Teleport(vec3(10000.0, 0.0, 50.0), Rotator());
        Other = CodeOf(own.Error);
)");
    REQUIRE(test.ready);
    const ObjectHandle cart = test.SpawnRooted(TypeIdOf<Actor>(), ComponentMobility::Movable);
    REQUIRE(!cart.IsNull() && test.Spawn(cart));
    test.scene->control.instant = false;
    test.scene->control.cells[0].ready = true;
    REQUIRE(test.scene->Frames(3));
    CHECK(test.Int(OutcomeId) == CodePending && test.bridge.RequestCount() == 1);

    REQUIRE(test.World().DestroyActor(cart));
    REQUIRE(test.scene->Frames(3));
    CHECK(test.Int(OutcomeId) == CodeFailed);
    CHECK(test.bridge.RequestCount() == 1);

    REQUIRE(test.World().DestroyActor(test.actor));
    REQUIRE(test.scene->Frames(3));
    CHECK(test.bridge.RequestCount() == 0 && test.bridge.SourceCount() == 0);
    CHECK(test.Faults() == 0);
}

// 권한이 없는 Actor(서버에서 받은 것)는 옮기지 않는다. 클라이언트가 스스로 만든 Actor는 권한이
// 있어 옮긴다. 움직일 수 없는 Actor는 옮기지 않고 까닭을 남긴다.
TEST(ScriptTeleport_RefusesWithoutAuthorityOrMobility) {
    {
        TeleportScene test(GoToSecondCell);
        REQUIRE(test.ready && test.Spawn());
        test.World().SetHasAuthority(false);
        REQUIRE(test.World().MarkActorReceived(test.actor));
        REQUIRE(test.scene->Frames(2));
        CHECK(test.Int(OutcomeId) == CodeNotAuthority);
        CHECK(test.LocationOf(test.actor) == Vec3d::Zero());
        CHECK(test.bridge.SourceCount() == 0);
    }
    {
        TeleportScene test(GoToSecondCell);
        REQUIRE(test.ready && test.Spawn());
        test.World().SetHasAuthority(false);
        REQUIRE(test.scene->Frames(SettleFrames));
        CHECK(test.Int(OutcomeId) == CodeNone);
        CHECK(test.LocationOf(test.actor) == SecondCellPlace);
    }
    {
        Logs logs;
        TeleportScene test(GoToSecondCell);
        REQUIRE(test.ready && test.Spawn({}, ComponentMobility::Static));
        REQUIRE(test.scene->Frames(SettleFrames));
        CHECK(test.Int(OutcomeId) == CodeInvalidArgument);
        CHECK(test.LocationOf(test.actor) == Vec3d::Zero());
        CHECK(logs.Contains("its root component is not Movable"));
    }
}

// 목적지가 막혔으면 가까운 빈자리에 놓는다. 빈자리가 없으면 제자리에 남고 `Failed`다.
TEST(ScriptTeleport_BlockedDestination) {
    {
        TeleportScene test(GoToSecondCell, {.cells = 1, .streaming = false}, true);
        REQUIRE(test.ready && test.Spawn());
        // 벽 앞면이 상자에 5 cm 들어온다.
        REQUIRE(test.AddBox(test.actor, Vec3d(BoxHalf, BoxHalf, BoxHalf)) &&
                test.AddWall(SecondCellPlace.x + 0.5 * BoxHalf, 1.0));
        REQUIRE(test.scene->Frames(2));
        CHECK(test.Int(OutcomeId) == CodeNone);
        const Vec3d expected = SecondCellPlace - Vec3d(0.5 * BoxHalf, 0.0, 0.0);
        CHECK((test.LocationOf(test.actor) - expected).Length() < SpotTolerance);
        CHECK(test.Faults() == 0);
    }
    {
        TeleportScene test(GoToSecondCell, {.cells = 1, .streaming = false}, true);
        REQUIRE(test.ready && test.Spawn());
        // 두 벽 사이가 상자의 절반이다. 앞 벽에 더 깊이 들어가 뒤로 밀려도 뒤 벽에 막힌다.
        const double front = SecondCellPlace.x + 0.7 * BoxHalf;
        REQUIRE(test.AddBox(test.actor, Vec3d(BoxHalf, BoxHalf, BoxHalf)) &&
                test.AddWall(front, 1.0) && test.AddWall(front - BoxHalf, -1.0));
        REQUIRE(test.scene->Frames(2));
        CHECK(test.Int(OutcomeId) == CodeFailed);
        CHECK(test.LocationOf(test.actor) == Vec3d::Zero());
        CHECK(test.Faults() == 0);
    }
}

// 기다리는 동안 World가 끝나도 남는 요청이나 소스 등록이 없다(소멸자가 본다).
TEST(ScriptTeleport_WorldEndsWhileWaiting) {
    TeleportScene test(GoToSecondCell);
    REQUIRE(test.ready && test.Spawn());
    test.scene->control.instant = false;
    REQUIRE(test.scene->Frames(3));
    CHECK(test.bridge.RequestCount() == 1 && test.bridge.SourceCount() == 1);
}

} // namespace script_teleport_tests_file
