// 고른 Actor의 link 정의 그리기 시험이다(Docs/Design/Navigation 10.5·10.7절 NV10c). navmesh를
// 짓지 않은 편집 World에서 콘솔 변수와 선택만으로 나오는 선과 면을 본다.
#include "NavLevelAttachFixture.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavLink.h>
#include <Navigation/NavLinkComponent.h>
#include <Navigation/NavLinkCustomComponent.h>
#include <Platform/PlatformMath.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::test::nav_link_definition_draw_tests_file {

using namespace nav_level_attach_fixture;

namespace {

constexpr float DefinitionThickness = 3.5f;
constexpr Color SnapColor(150, 160, 150, 48);
// 색을 정하지 않은 프로젝트 area의 색이다.
constexpr Color MudColor(255, 0, 255);
constexpr double PointTolerance = 1.0e-3; // cm
constexpr usize ShortArcSegments = 8;
constexpr usize LongestArcSegments = 64;
constexpr usize LinesPerArrow = 2;
// 10각 원기둥의 옆면 20개와 위아래 면 16개다.
constexpr usize TrianglesPerCylinder = 36;
constexpr usize CylindersPerLink = 2;
constexpr double WalkerStep = 20.0; // cm
constexpr double JumperStep = 50.0; // cm

// 높이가 같은 agent 둘과 다른 agent 하나, area 하나를 둔다.
constexpr const char* AgentsLayer = R"({
  "Navigation": {
    "supportedAgents": [ { "name": "Walker", "agent": { "maxStepHeight": 20 } },
                         { "name": "Runner", "agent": { "maxStepHeight": 20, "radius": 60 } },
                         { "name": "Jumper", "agent": { "maxStepHeight": 50 } } ],
    "areas": [ { "name": "Mud" } ]
  }
})";

bool SamePoint(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).Length() < PointTolerance;
}

struct LinkScene : AttachFixture {
    explicit LinkScene(WorldKind kind = WorldKind::Editor) noexcept
        : AttachFixture(DebugDrawWorld{.kind = kind, .layer = AgentsLayer, .selection = true}) {
        ready = ready && Console("navigation.draw true");
    }

    bool Console(StringView line) noexcept {
        rocks::config::ConfigContext& context = settings.Context();
        return context.ExecuteConsoleLine(line, nullptr) && context.Sync();
    }

    // at에 놓인 Actor에 link 컴포넌트를 붙인다. 컴포넌트다(실패면 빈 handle).
    ObjectHandle AddLinks(Span<const NavLink> links, const Transform& at = Transform()) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<NavLinkComponent>(actor.Value());
        if (!added) {
            return {};
        }

        auto placed =
            world->With<NavLinkComponent>(added.Value(), [&](NavLinkComponent& value) noexcept {
                return value.SetRelativeLocation(at.translation).IsOk() &&
                       value.SetRelativeRotation(at.rotation).IsOk() &&
                       value.SetRelativeScale(at.scale).IsOk() && value.SetLinks(links).IsOk();
            });
        return placed && placed.Value() ? added.Value() : ObjectHandle{};
    }

    ObjectHandle AddLink(const NavLink& link, const Transform& at = Transform()) noexcept {
        return AddLinks(Span<const NavLink>(&link, 1), at);
    }

    void Select(ObjectHandle component, bool selected = true) noexcept {
        world->GetSubsystem<RenderSceneSubsystem>()->SetEditorSelection(
            component, selected ? EditorSelectionMark::Selected : EditorSelectionMark::None);
    }

    const LineBatcher& Draw() noexcept {
        auto* const lines = world->GetSubsystem<LineBatchSubsystem>();
        const DebugDrawView view{};
        lines->DrawSources(&view);
        return lines->SourceBatcher();
    }

    bool DrawsNothing() noexcept {
        return Draw().IsEmpty();
    }
};

// 길이 100cm인 link다.
NavLink ShortLink(NavLinkDirection direction = NavLinkDirection::BothWays,
                  uint32 agents = 1u) noexcept {
    NavLink link;
    link.left = Vec3d(0.0, 0.0, 0.0);
    link.right = Vec3d(100.0, 0.0, 0.0);
    link.direction = direction;
    link.supportedAgents = agents;
    return link;
}

usize LinesOf(const LineBatcher& drawn, Color color) noexcept {
    usize count = 0;
    for (const BatchedLine& line : drawn.Lines()) {
        count += line.color == color && line.thickness == DefinitionThickness ? 1u : 0u;
    }

    return count;
}

// tip에서 나가는 선(화살촉의 날개)의 수다. 호는 left에서 시작하므로 그 첫 조각을 뺀다.
usize ArrowLinesAt(const LineBatcher& drawn, const Vec3d& tip, usize segments) noexcept {
    usize count = 0;
    for (usize i = segments; i < drawn.Lines().Size(); ++i) {
        count += SamePoint(drawn.Lines()[i].start, tip) ? 1u : 0u;
    }

    return count;
}

// 가장 높은 면의 꼭짓점이다.
double HighestTriangle(const LineBatcher& drawn) noexcept {
    double highest = 0.0;
    for (const BatchedTriangle& triangle : drawn.Triangles()) {
        highest =
            math::Max(highest, math::Max(triangle.a.z, math::Max(triangle.b.z, triangle.c.z)));
    }

    return highest;
}

} // namespace

// --- 언제 그리는가 ---

TEST(NavLinkDefinitionDraw_OnlySelectedActors) {
    LinkScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle first = scene.AddLink(ShortLink());
    const ObjectHandle second = scene.AddLink(ShortLink());
    REQUIRE(!first.IsNull() && !second.IsNull());
    // navmesh를 짓지 않았는데도 고르면 보인다.
    CHECK(scene.DrawsNothing());
    scene.Select(first);
    const usize one = scene.Draw().Lines().Size();
    CHECK(one == ShortArcSegments + 2 * LinesPerArrow);
    scene.Select(second);
    CHECK(scene.Draw().Lines().Size() == 2 * one);
    scene.Select(first, false);
    scene.Select(second, false);
    CHECK(scene.DrawsNothing());
}

#if ROCKS_WITH_EDITOR_DATA
TEST(NavLinkDefinitionDraw_HiddenActorsAreSkipped) {
    LinkScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle link = scene.AddLink(ShortLink());
    REQUIRE(!link.IsNull());
    scene.Select(link);
    REQUIRE(!scene.DrawsNothing());
    auto owner = scene.world->With<NavLinkComponent>(
        link, [](const NavLinkComponent& value) noexcept { return value.GetOwner(); });
    REQUIRE(owner);
    const auto hide = [&](bool hidden) noexcept {
        return scene.world
            ->With<Actor>(
                owner.Value(),
                [&](Actor& value) noexcept { value.SetTemporarilyHiddenInEditor(hidden); })
            .IsOk();
    };
    REQUIRE(hide(true));
    CHECK(scene.DrawsNothing());
    REQUIRE(hide(false));
    CHECK(!scene.DrawsNothing());
}
#endif

TEST(NavLinkDefinitionDraw_FollowsTheConsole) {
    LinkScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle link = scene.AddLink(ShortLink());
    REQUIRE(!link.IsNull());
    scene.Select(link);
    CHECK(!scene.DrawsNothing());
    REQUIRE(scene.Console("navigation.draw false"));
    CHECK(scene.DrawsNothing());
    REQUIRE(scene.Console("navigation.draw true") && scene.Console("navigation.draw_links false"));
    CHECK(scene.DrawsNothing());

    // 정의에는 agent가 없으므로 다른 agent만 보는 설정이 가리지 않는다.
    REQUIRE(scene.Console("navigation.draw_links true") &&
            scene.Console("navigation.draw_agent 1"));
    CHECK(scene.Draw().Lines().Size() == ShortArcSegments + 2 * LinesPerArrow);
}

TEST(NavLinkDefinitionDraw_NotInTheGame) {
    LinkScene scene(WorldKind::Game);
    REQUIRE(scene.ready);
    const ObjectHandle link = scene.AddLink(ShortLink());
    REQUIRE(!link.IsNull());
    scene.Select(link);
    CHECK(scene.DrawsNothing());
}

TEST(NavLinkDefinitionDraw_RemovedActorsAreSkipped) {
    LinkScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle link = scene.AddLink(ShortLink());
    REQUIRE(!link.IsNull());
    scene.Select(link);
    CHECK(!scene.DrawsNothing());
    REQUIRE(scene.world->DestroyComponent(link).IsOk() && scene.world->Settle().IsOk());
    CHECK(scene.DrawsNothing());
}

// --- 모양 ---

TEST(NavLinkDefinitionDraw_ArrowsPointWhereTheLinkGoes) {
    const Vec3d left(0.0, 0.0, 0.0);
    const Vec3d right(100.0, 0.0, 0.0);
    struct Case {
        NavLinkDirection direction;
        usize atLeft;
        usize atRight;
    };
    const Case cases[] = {{NavLinkDirection::LeftToRight, 0, LinesPerArrow},
                          {NavLinkDirection::RightToLeft, LinesPerArrow, 0},
                          {NavLinkDirection::BothWays, LinesPerArrow, LinesPerArrow}};
    for (const Case& expected : cases) {
        LinkScene scene;
        REQUIRE(scene.ready);
        const ObjectHandle link = scene.AddLink(ShortLink(expected.direction));
        REQUIRE(!link.IsNull());
        scene.Select(link);
        const LineBatcher& drawn = scene.Draw();
        CHECK(drawn.Lines().Size() == ShortArcSegments + expected.atLeft + expected.atRight);
        CHECK(ArrowLinesAt(drawn, left, ShortArcSegments) == expected.atLeft);
        CHECK(ArrowLinesAt(drawn, right, ShortArcSegments) == expected.atRight);
    }
}

TEST(NavLinkDefinitionDraw_MovesWithTheComponent) {
    LinkScene scene;
    REQUIRE(scene.ready);
    // 오른쪽(+Y)을 보고 두 배로 크다.
    const Transform at(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(500.0, 40.0, 10.0),
                       Vec3d(2.0, 2.0, 2.0));
    const ObjectHandle link = scene.AddLink(ShortLink(NavLinkDirection::LeftToRight), at);
    REQUIRE(!link.IsNull());
    scene.Select(link);
    const LineBatcher& drawn = scene.Draw();
    const Vec3d end(500.0, 240.0, 10.0);
    REQUIRE(drawn.Lines().Size() == ShortArcSegments + LinesPerArrow);
    CHECK(SamePoint(drawn.Lines()[0].start, at.translation));
    CHECK(SamePoint(drawn.Lines()[ShortArcSegments - 1].end, end));
    CHECK(ArrowLinesAt(drawn, end, ShortArcSegments) == LinesPerArrow);
    // 붙는 범위는 배율을 따르지 않는다. 짓기도 월드 단위의 반경을 쓴다.
    double reach = 0.0;
    for (const BatchedTriangle& triangle : drawn.Triangles()) {
        reach = math::Max(reach, triangle.a.x - at.translation.x);
    }

    CHECK(math::Abs(reach - NavLink::DefaultSnapRadius) < PointTolerance);
}

// 긴 link는 조각이 늘지만 상한이 있다.
TEST(NavLinkDefinitionDraw_LongArcsAreCapped) {
    struct Case {
        double length;
        usize segments;
    };
    const Case cases[] = {{100.0, ShortArcSegments}, {500.0, 20}, {5000.0, LongestArcSegments}};
    for (const Case& expected : cases) {
        LinkScene scene;
        REQUIRE(scene.ready);
        NavLink link = ShortLink(NavLinkDirection::LeftToRight);
        link.right.x = expected.length;
        const ObjectHandle component = scene.AddLink(link);
        REQUIRE(!component.IsNull());
        scene.Select(component);
        CHECK(scene.Draw().Lines().Size() == expected.segments + LinesPerArrow);
    }
}

TEST(NavLinkDefinitionDraw_EveryLinkOfTheComponent) {
    LinkScene scene;
    REQUIRE(scene.ready);
    NavLink links[] = {ShortLink(NavLinkDirection::LeftToRight), ShortLink(), ShortLink()};
    // 유한하지 않은 link는 빠지고 나머지는 남는다.
    links[1].left.x = platform::PlatformMath::QuietNaN<double>();
    const ObjectHandle component = scene.AddLinks(Span<const NavLink>(links));
    REQUIRE(!component.IsNull());
    scene.Select(component);
    CHECK(scene.Draw().Lines().Size() == 2 * ShortArcSegments + 3 * LinesPerArrow);
}

TEST(NavLinkDefinitionDraw_SmartLinks) {
    LinkScene scene;
    REQUIRE(scene.ready);
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor.IsOk());
    auto added = scene.world->AddComponent<NavLinkCustomComponent>(actor.Value());
    REQUIRE(added.IsOk());
    scene.Select(added.Value());
    const LineBatcher& drawn = scene.Draw();
    CHECK(!drawn.Lines().IsEmpty() && !drawn.Triangles().IsEmpty());
}

// --- agent와 area ---

TEST(NavLinkDefinitionDraw_SnapRangesPerStepHeight) {
    struct Case {
        uint32 agents;
        usize cylinders;
        double highest;
    };
    // bit 0과 1은 높이가 같고, bit 2는 다르다. bit 3은 없는 agent다.
    const Case cases[] = {{0b0001, 1, WalkerStep},
                          {0b0011, 1, WalkerStep},
                          {0b0100, 1, JumperStep},
                          {0b0111, 2, JumperStep},
                          {0b1001, 1, WalkerStep}};
    for (const Case& expected : cases) {
        LinkScene scene;
        REQUIRE(scene.ready);
        const ObjectHandle link =
            scene.AddLink(ShortLink(NavLinkDirection::BothWays, expected.agents));
        REQUIRE(!link.IsNull());
        scene.Select(link);
        const LineBatcher& drawn = scene.Draw();
        CHECK(drawn.Triangles().Size() ==
              expected.cylinders * CylindersPerLink * TrianglesPerCylinder);
        CHECK(math::Abs(HighestTriangle(drawn) - expected.highest) < PointTolerance);
        for (const BatchedTriangle& triangle : drawn.Triangles()) {
            CHECK(triangle.color == SnapColor);
        }
    }
}

TEST(NavLinkDefinitionDraw_NoSupportedAgentDrawsNothing) {
    LinkScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle nobody = scene.AddLink(ShortLink(NavLinkDirection::BothWays, 0));
    const ObjectHandle missing = scene.AddLink(ShortLink(NavLinkDirection::BothWays, 0b1000));
    REQUIRE(!nobody.IsNull() && !missing.IsNull());
    scene.Select(nobody);
    scene.Select(missing);
    CHECK(scene.DrawsNothing());
}

TEST(NavLinkDefinitionDraw_WithoutSnapRadiusOnlyTheArc) {
    LinkScene scene;
    REQUIRE(scene.ready);
    NavLink link = ShortLink();
    link.snapRadius = 0.0;
    const ObjectHandle component = scene.AddLink(link);
    REQUIRE(!component.IsNull());
    scene.Select(component);
    const LineBatcher& drawn = scene.Draw();
    CHECK(drawn.Lines().Size() == ShortArcSegments + 2 * LinesPerArrow);
    CHECK(drawn.Triangles().IsEmpty());
}

TEST(NavLinkDefinitionDraw_AreaColors) {
    LinkScene scene;
    REQUIRE(scene.ready);
    auto mud = scene.settings.names.TryIntern("Mud");
    auto unknown = scene.settings.names.TryIntern("Nowhere");
    REQUIRE(mud.IsOk() && unknown.IsOk());
    NavLink link = ShortLink(NavLinkDirection::LeftToRight);
    link.area = mud.Value();
    const ObjectHandle muddy = scene.AddLink(link);
    link.area = unknown.Value();
    const ObjectHandle lost = scene.AddLink(link);
    REQUIRE(!muddy.IsNull() && !lost.IsNull());
    const usize lines = ShortArcSegments + LinesPerArrow;
    scene.Select(muddy);
    CHECK(LinesOf(scene.Draw(), MudColor) == lines);
    scene.Select(muddy, false);
    // 모르는 area는 기본 area의 색이다.
    scene.Select(lost);
    CHECK(LinesOf(scene.Draw(), NavAreaTable().DrawColor(NavAreaDefault)) == lines);
}

} // namespace rocks::test::nav_link_definition_draw_tests_file
