#include "../../GameplayDebugger/Tests/DebuggerPanel.h"
#include "../Private/Debugger/NavigationDebuggerCategories.h"
#include "../Private/NavDebugColors.h"
#include "NavLevelAttachFixture.h"
#include "NavTileJobGate.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/LocalPlayer.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <TestSupport/NFailAllocator.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// 게임플레이 디버거의 Navmesh 항목 시험이다(Docs/Design/GameplayDebugger 4.5절).
namespace rocks::test {

namespace nav_mesh_debugger_category_tests_file {

namespace {

using namespace nav_level_attach_fixture;
using gameplay_debugger_test::DebuggerPanel;
using nav_tile_job_gate::GateOpener;
using nav_tile_job_gate::TestGate;
using nav_tile_job_gate::TileJobHooksScope;
using nav_tile_job_gate::TileWorkers;
using navigation::NavForbiddenColor;
using navigation::NavLinkArcHeight;
using navigation::NavLinkArcSegments;
using navigation::NavLinkColor;
using Kind = GameplayDebuggerShapeKind;

constexpr usize NextAgentKey = 0;
constexpr usize FollowKey = 1;
constexpr usize LockKey = 2;

constexpr usize WorkLine = 0;
constexpr usize AgentsLine = 1;
constexpr usize NavMeshLine = 2;

constexpr float RunnerRadius = 60.0f;
constexpr double LinkHalf = 200.0;
constexpr double LinkZ = 10.0;

const Vec3d Center(0.0, 0.0, 0.0);
// 가운데에서 tile 둘만큼 떨어져 있다.
const Vec3d Aside(2000.0, 0.0, 0.0);
const Vec3d Outside(20000.0, 0.0, 0.0);

bool Run(AttachFixture& fixture, StringView line) noexcept {
    rocks::config::ConfigContext& context = fixture.settings.Context();
    return context.ExecuteConsoleLine(line, nullptr) && context.Sync();
}

ObjectHandle SpawnAt(World& world, const Vec3d& location) noexcept {
    const auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return {};
    }

    const auto root = world.AddComponent<SceneComponent>(actor.Value());
    if (!root) {
        return {};
    }

    const auto rooted = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(root.Value()).IsOk();
    });
    const auto placed =
        world.With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
            return value.SetRelativeLocation(location).IsOk();
        });
    return rooted && rooted.Value() && placed && placed.Value() ? actor.Value() : ObjectHandle{};
}

ObjectHandle SpawnCharacter(World& world, float radius) noexcept {
    const auto character = world.SpawnActor<Character>();
    if (!character) {
        return {};
    }

    ObjectHandle capsule;
    (void)world.With<Character>(character.Value(), [&](Character& value) noexcept {
        capsule = value.CapsuleComponentHandle();
    });
    const auto sized = world.With<CapsuleComponent>(capsule, [&](CapsuleComponent& value) noexcept {
        return value.SetCapsuleRadius(radius).IsOk();
    });
    return sized && sized.Value() ? character.Value() : ObjectHandle{};
}

struct NavMeshPanel : DebuggerPanel {
    NavMeshPanel() noexcept : DebuggerPanel(navigation::NavigationDebuggerCategories(), "Navmesh") {
    }

    // kind이고 색이 color인 도형의 수다.
    usize CountColored(Kind kind, Color color) const noexcept {
        usize count = 0;
        for (const GameplayDebuggerShape& shape : report.Shapes()) {
            count += shape.kind == kind && shape.color == color ? 1 : 0;
        }

        return count;
    }

    // 다각형이 있고 모두 center에서 tile 한 변보다 가까운지다.
    bool ShowsOneTileAround(const Vec3d& center) const noexcept {
        for (const GameplayDebuggerShape& shape : report.Shapes()) {
            if (shape.kind != Kind::Polygon) {
                continue;
            }

            for (const Vec3d& vertex : report.VerticesOf(shape)) {
                if (math::Abs(vertex.x - center.x) > DefaultTileWidth ||
                    math::Abs(vertex.y - center.y) > DefaultTileWidth) {
                    return false;
                }
            }
        }

        return CountShapes(Kind::Polygon) > 0;
    }
};

// 넓은 바닥의 navmesh가 있는 World다.
struct FloorScene : AttachFixture {
    explicit FloorScene(StringView layer = {}) noexcept
        : AttachFixture(DebugDrawWorld{.layer = layer}) {
    }

    // 한 tile만 보이게 하고 시작한다.
    bool Open() noexcept {
        return ready && AddWideFloor() && world->BeginPlay().IsOk() &&
               Run(*this, "navigation.debugger_tiles 1");
    }
};

} // namespace

TEST(NavMeshDebugger_ShowsTheTilesAroundTheTarget) {
    FloorScene scene;
    REQUIRE(scene.Open());
    const ObjectHandle target = SpawnAt(*scene.world, Aside);
    REQUIRE(!target.IsNull());
    NavMeshPanel panel;
    panel.Collect(*scene.world, target);
    CHECK(panel.LineCount() == 5);
    CHECK(panel.Says(WorkLine, "Pending tiles: 0, running jobs: 0"));
    CHECK(panel.RunColor(WorkLine, "0") == Color::Green());
    CHECK(panel.Says(AgentsLine, "Agents: (unnamed)"));
    CHECK(panel.Says(NavMeshLine, "Navmesh: (unnamed)"));
    CHECK(panel.Says(3, "[Shift+M] Shown around: target"));
    CHECK(panel.Says(4, "[Shift+L] Not locked"));
    CHECK(panel.ShowsOneTileAround(Aside));
    CHECK(panel.CountColored(Kind::Polygon, scene.Navigation().Areas().DrawColor(NavAreaDefault)) ==
          panel.CountShapes(Kind::Polygon));

    // 가운데 tile의 둘레는 모두 온전한 tile이라 모양이 같다. 짝수는 하나 올린다.
    // tile의 경계에 서면 가운데 tile이 하나로 정해지지 않는다.
    panel.viewLocation = Vec3d(100.0, 100.0, 0.0);
    panel.Collect(*scene.world, {});
    const usize one = panel.CountShapes(Kind::Polygon);
    REQUIRE(one > 0);
    const auto firstVertex = [&]() noexcept {
        return panel.report.VerticesOf(*panel.Shape(Kind::Polygon, 0))[0];
    };
    const Vec3d middle = firstVertex();
    REQUIRE(Run(scene, "navigation.debugger_tiles 2"));
    panel.Collect(*scene.world, {});
    CHECK(panel.CountShapes(Kind::Polygon) == one * 9);
    REQUIRE(Run(scene, "navigation.debugger_tiles 3"));
    panel.Collect(*scene.world, {});
    CHECK(panel.CountShapes(Kind::Polygon) == one * 9);
    // 가운데 tile부터 넣는다. 도형이 상한을 넘으면 바깥 tile이 빠진다.
    CHECK(firstVertex() == middle);
}

// 메모리가 모자라면 tile이 없다고 하지 않고 다 모으지 못했다고 한다.
TEST(NavMeshDebugger_TellsWhenMemoryRunsOut) {
    FloorScene scene;
    REQUIRE(scene.Open());
    SystemAllocator system;
    NFailAllocator failing(system);
    auto made = navigation::NavigationDebuggerCategories()[0].create(failing);
    REQUIRE(made.IsOk());
    NavMeshPanel panel;
    panel.category = Move(made.Value());
    const GameplayDebuggerContext context = panel.ContextOf(*scene.world, {}, {});
    failing.FailFromAttempt(1);
    panel.category->Collect(context, panel.report);
    CHECK(panel.report.IsIncomplete() && panel.report.Shapes().IsEmpty());
    CHECK(panel.Says(NavMeshLine, "Navmesh: (unnamed)"));

    // tile은 찾았는데 모양을 꺼내지 못했다.
    failing.FailFromAttempt(2);
    panel.report.Clear();
    panel.category->Collect(context, panel.report);
    CHECK(panel.report.IsIncomplete());
    CHECK(panel.Says(NavMeshLine, "Navmesh: (unnamed)"));

    failing.DisableFailure();
    panel.Collect(*scene.world, {});
    CHECK(panel.ShowsOneTileAround(Center));
}

// 대상이 없으면 플레이어의 Pawn, 그것도 없으면 시점의 둘레다.
TEST(NavMeshDebugger_FallsBackToThePlayer) {
    FloorScene scene;
    REQUIRE(scene.Open());
    const ObjectHandle target = SpawnAt(*scene.world, Center);
    NavMeshPanel panel;
    panel.viewLocation = Aside;
    panel.Collect(*scene.world, {});
    CHECK(panel.ShowsOneTileAround(Aside) && panel.LineCount() == 4);

    panel.viewLocation = Outside;
    panel.playerPawn = SpawnAt(*scene.world, Aside);
    REQUIRE(!target.IsNull() && !panel.playerPawn.IsNull());
    panel.Collect(*scene.world, {});
    CHECK(panel.ShowsOneTileAround(Aside));

    // 대상이 없을 때 누른 키는 아무것도 바꾸지 않는다.
    panel.Press(*scene.world, {}, FollowKey);
    panel.Collect(*scene.world, target);
    CHECK(panel.ShowsOneTileAround(Center));
    CHECK(panel.Says(3, "[Shift+M] Shown around: target"));
    panel.Press(*scene.world, target, FollowKey);
    panel.Collect(*scene.world, target);
    CHECK(panel.ShowsOneTileAround(Aside));
    CHECK(panel.Says(3, "[Shift+M] Shown around: player"));

    // 대상을 놓으면 다음 대상은 다시 그 둘레를 본다.
    panel.Collect(*scene.world, {});
    panel.Collect(*scene.world, target);
    CHECK(panel.ShowsOneTileAround(Center));
}

TEST(NavMeshDebugger_LockKeepsTheArea) {
    FloorScene scene;
    REQUIRE(scene.Open());
    const ObjectHandle first = SpawnAt(*scene.world, Aside);
    const ObjectHandle second = SpawnAt(*scene.world, Center);
    REQUIRE(!first.IsNull() && !second.IsNull());
    NavMeshPanel panel;
    panel.Press(*scene.world, first, LockKey);
    panel.Collect(*scene.world, second);
    CHECK(panel.ShowsOneTileAround(Aside));
    CHECK(panel.Says(4, "[Shift+L] Locked at 2000.00, 0.00, 0.00"));

    panel.Press(*scene.world, second, LockKey);
    panel.Collect(*scene.world, second);
    CHECK(panel.ShowsOneTileAround(Center));
    CHECK(panel.Says(4, "[Shift+L] Not locked"));
}

TEST(NavMeshDebugger_ChoosesTheAgentOfTheTarget) {
    FloorScene scene{StringView(WalkerRunnerLayer)};
    REQUIRE(RegisterGameplayTypes(scene.modules));
    REQUIRE(scene.Open());
    const ObjectHandle walker = SpawnCharacter(*scene.world, Character::DefaultCapsuleRadius);
    const ObjectHandle runner = SpawnCharacter(*scene.world, RunnerRadius);
    const ObjectHandle prop = SpawnAt(*scene.world, Center);
    REQUIRE(!walker.IsNull() && !runner.IsNull() && !prop.IsNull());
    NavMeshPanel panel;
    panel.Collect(*scene.world, runner);
    CHECK(panel.Says(AgentsLine, "Agents: Walker | Runner"));
    CHECK(panel.Says(NavMeshLine, "Navmesh: [2/2] Runner"));
    CHECK(panel.Says(3, "[Shift+N] Next agent"));
    panel.Collect(*scene.world, walker);
    CHECK(panel.Says(NavMeshLine, "Navmesh: [1/2] Walker"));

    // 고른 agent는 대상이 바뀔 때까지 남는다. 이동 컴포넌트가 없는 대상도 바꾸지 않는다.
    panel.Press(*scene.world, walker, NextAgentKey);
    panel.Collect(*scene.world, walker);
    CHECK(panel.Says(NavMeshLine, "Navmesh: [2/2] Runner"));
    panel.Collect(*scene.world, prop);
    CHECK(panel.Says(NavMeshLine, "Navmesh: [2/2] Runner"));
    panel.Press(*scene.world, prop, NextAgentKey);
    panel.Collect(*scene.world, prop);
    CHECK(panel.Says(NavMeshLine, "Navmesh: [1/2] Walker"));
    panel.Collect(*scene.world, runner);
    CHECK(panel.Says(NavMeshLine, "Navmesh: [2/2] Runner"));
}

TEST(NavMeshDebugger_TellsWhyNothingIsShown) {
    FloorScene scene;
    REQUIRE(scene.ready);
    NavMeshPanel panel;
    panel.Collect(*scene.world, {});
    CHECK(panel.Says(NavMeshLine, "Navmesh: (unnamed) (not built)"));
    CHECK(panel.RunColor(NavMeshLine, " (not built)") == Color::Red());

    REQUIRE(scene.Open());
    const ObjectHandle target = SpawnAt(*scene.world, Outside);
    REQUIRE(!target.IsNull());
    panel.Collect(*scene.world, target);
    CHECK(panel.Says(NavMeshLine, "Navmesh: (unnamed) (too far from navmesh)"));
    CHECK(panel.RunColor(NavMeshLine, " (too far from navmesh)") == Color::Red());
    CHECK(panel.report.Shapes().IsEmpty());
}

TEST(NavMeshDebugger_WorldWithoutNavigation) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules));
    WorldDesc desc;
    desc.name = "WithoutNavigation";
    desc.context = {0x4e41564cull, 1};
    desc.timeStep = {TickSeconds, 0.25, 8};
    auto world = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
    REQUIRE(world && world.Value()->Initialize());
    NavMeshPanel panel;
    panel.Press(*world.Value(), {}, NextAgentKey);
    panel.Collect(*world.Value(), {});
    CHECK(panel.LineCount() == 1 && panel.Says(0, "This world has no navigation"));
    CHECK(panel.RunColor(0, "This world has no navigation") == Color::Red());
    world.Value().Reset();
    CHECK(modules.Unregister());
}

TEST(NavMeshDebugger_CountsTheTilesInWork) {
    TileWorkers workers(1);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    AttachFixture fixture(
        DebugDrawWorld{.layer = StringView(R"({ "Navigation": { "runtimeGeneration": "Dynamic",
                                                 "maxSimultaneousTileJobs": 1 } })"),
                       .scheduler = &workers.scheduler});
    GateOpener opener(gate);
    REQUIRE(fixture.ready && fixture.AddWideFloor() && fixture.world->BeginPlay());
    // 한 변이 tile보다 길어 tile 여럿에 닿는다.
    REQUIRE(fixture.AddBox(Center, Vec3d(600.0, 600.0, 100.0)) && fixture.Tick());
    REQUIRE(fixture.Navigation().RunningTileJobCount() == 1 && gate.WaitEntered());
    const usize pending = fixture.Navigation().PendingTileCount();
    REQUIRE(pending > 0);
    NavMeshPanel panel;
    panel.Collect(*fixture.world, {});
    CHECK(panel.Says(WorkLine, "Pending tiles: {}, running jobs: 1", pending));
    CHECK(panel.RunColor(WorkLine, "1") == Color::Red());
}

TEST(NavMeshDebugger_PaintsForbiddenAreasWhenAsked) {
    FloorScene scene;
    REQUIRE(scene.ready);
    const auto area = scene.settings.names.TryIntern(StringView(NavAreaLowHeightName));
    const ObjectHandle volume = scene.AddHole(Center);
    REQUIRE(area && !volume.IsNull());
    REQUIRE(scene.world->With<NavModifierVolume>(
        volume, [&](NavModifierVolume& value) noexcept { value.SetArea(area.Value()); }));
    REQUIRE(scene.Open());
    const Color low = scene.Navigation().Areas().DrawColor(NavAreaLowHeight);
    REQUIRE(low != NavForbiddenColor);
    NavMeshPanel panel;
    panel.Collect(*scene.world, {});
    const usize painted = panel.CountColored(Kind::Polygon, low);
    CHECK(painted > 0 && panel.CountColored(Kind::Polygon, NavForbiddenColor) == 0);

    REQUIRE(Run(scene, "navigation.debugger_forbidden true"));
    panel.Collect(*scene.world, {});
    CHECK(panel.CountColored(Kind::Polygon, low) == 0);
    CHECK(panel.CountColored(Kind::Polygon, NavForbiddenColor) == painted);
}

namespace {

// 틈을 건너는 link 하나가 있는 navmesh를 모은다.
bool CollectLink(NavLinkDirection direction, NavMeshPanel& panel) noexcept {
    AttachFixture fixture(DebugDrawWorld{});
    if (!fixture.ready || !fixture.AddFloors(NarrowBridge)) {
        return false;
    }

    NavLink link;
    link.left = Vec3d(-LinkHalf, 0.0, LinkZ);
    link.right = Vec3d(LinkHalf, 0.0, LinkZ);
    link.maxFallDownLength = 0.0;
    link.direction = direction;
    const auto proxy = fixture.world->SpawnActor<NavLinkProxy>();
    if (!proxy || !SetProxyLinks(fixture, proxy.Value(), Span<const NavLink>(&link, 1)) ||
        !fixture.world->BeginPlay()) {
        return false;
    }

    panel.Collect(*fixture.world, {});
    return true;
}

} // namespace

// 화살촉은 갈 수 있는 끝에만 있다.
TEST(NavMeshDebugger_LinksAreArcs) {
    const Color color = NavLinkColor(NavAreaTable(), NavAreaDefault);
    NavMeshPanel panel;
    REQUIRE(CollectLink(NavLinkDirection::BothWays, panel));
    CHECK(panel.CountShapes(Kind::Arrow) == 2 && panel.CountColored(Kind::Arrow, color) == 2);
    CHECK(panel.CountColored(Kind::Segment, color) == NavLinkArcSegments - 2);
    const GameplayDebuggerShape* const first = panel.Shape(Kind::Arrow, 0);
    const GameplayDebuggerShape* const last = panel.Shape(Kind::Arrow, 1);
    REQUIRE(first != nullptr && last != nullptr);
    // 두 화살표 모두 호의 바깥 끝을 가리킨다.
    CHECK(math::Abs(first->extent.x) > math::Abs(first->location.x));
    CHECK(math::Abs(last->extent.x) > math::Abs(last->location.x));
    CHECK(first->extent.x * last->extent.x < 0.0);
    const double height = (last->extent - first->extent).Length() * NavLinkArcHeight;
    CHECK(first->location.z > first->extent.z + height / 2.0);

    REQUIRE(CollectLink(NavLinkDirection::LeftToRight, panel));
    CHECK(panel.CountShapes(Kind::Arrow) == 1);
    CHECK(panel.CountColored(Kind::Segment, color) == NavLinkArcSegments - 1);
    const GameplayDebuggerShape* const only = panel.Shape(Kind::Arrow, 0);
    REQUIRE(only != nullptr);
    CHECK(only->extent.x > only->location.x);
}

} // namespace nav_mesh_debugger_category_tests_file

} // namespace rocks::test
