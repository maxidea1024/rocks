#include "NavMeshDebuggerCategory.h"

#include "../NavBoundsTiles.h"
#include "../NavDebugColors.h"
#include "../NavDebugConfig.h"
#include "../NavDebugLift.h"
#include "../NavMeshState.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <Navigation/NavDebugGeometryOptions.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks::navigation {

namespace {

// NavMeshDebuggerCategory::Keys의 차례다.
constexpr usize NextAgentKey = 0;
constexpr usize FollowKey = 1;
constexpr usize LockKey = 2;

constexpr usize AgentNameBytes = 128;

Color WorkColor(usize count) noexcept {
    return count == 0 ? Color::Green() : Color::Red();
}

void AddLinkArc(const NavDebugLink& link, const Vec3d& lift, Color color,
                GameplayDebuggerReport& out) noexcept {
    const Vec3d start = link.start + lift;
    const Vec3d end = link.end + lift;
    Vec3d previous = start;
    for (int i = 1; i <= NavLinkArcSegments; ++i) {
        const Vec3d point =
            NavLinkArcPoint(start, end, static_cast<double>(i) / NavLinkArcSegments);
        // 갈 수 있는 끝에 화살촉을 단다.
        if (i == NavLinkArcSegments) {
            out.AddArrow(previous, point, color);
        } else if (i == 1 && link.bidirectional) {
            out.AddArrow(point, previous, color);
        } else {
            out.AddSegment(previous, point, color);
        }

        previous = point;
    }
}

} // namespace

NavMeshDebuggerCategory::NavMeshDebuggerCategory(Allocator& allocator) noexcept
    : tiles_(allocator), geometry_(allocator) {
}

Span<const GameplayDebuggerKey> NavMeshDebuggerCategory::Keys() noexcept {
    static constexpr GameplayDebuggerKey keys[] = {
        {.key = input::Key::N, .shift = true, .help = "Show the navmesh of the next agent"},
        {.key = input::Key::M,
         .shift = true,
         .help = "Switch between the area around the target and around the player"},
        {.key = input::Key::L, .shift = true, .help = "Lock or unlock the shown area"}};
    return Span<const GameplayDebuggerKey>(keys);
}

Vec3d NavMeshDebuggerCategory::FollowedLocation(
    const GameplayDebuggerContext& context) const noexcept {
    const ObjectHandle actor = FollowsTarget(context) ? context.target : context.playerPawn;
    const auto location = context.world.With<Actor>(
        actor, [](Actor& value) noexcept { return value.ActorLocation(); });
    return location ? location.Value() : context.viewLocation;
}

void NavMeshDebuggerCategory::OnKey(const GameplayDebuggerContext& context, usize key) noexcept {
    if (key == NextAgentKey) {
        auto* const navigation = context.world.GetSubsystem<NavigationWorldSubsystem>();
        if (navigation != nullptr && navigation->AgentCount() > 0) {
            agent_ = (agent_ + 1) % navigation->AgentCount();
        }
    } else if (key == FollowKey) {
        followsPlayer_ = !context.target.IsNull() && !followsPlayer_;
    } else if (key == LockKey) {
        locked_ =
            locked_.HasValue() ? Optional<Vec3d>{} : Optional<Vec3d>(FollowedLocation(context));
    }
}

void NavMeshDebuggerCategory::Collect(const GameplayDebuggerContext& context,
                                      GameplayDebuggerReport& out) noexcept {
    auto* const navigation = context.world.GetSubsystem<NavigationWorldSubsystem>();
    if (navigation == nullptr || navigation->AgentCount() == 0) {
        out.Line().Colored(Color::Red(), "This world has no navigation");
        return;
    }

    // 대상이 없어지면 다음 대상은 다시 그 둘레를 본다.
    followsPlayer_ = followsPlayer_ && !context.target.IsNull();
    ChooseAgent(context, *navigation);
    const usize pending = navigation->PendingTileCount();
    const usize running = navigation->RunningTileJobCount();
    out.Line()
        .Text("Pending tiles: ")
        .Colored(WorkColor(pending), pending)
        .Text(", running jobs: ")
        .Colored(WorkColor(running), running);

    const NavMesh& navMesh = navigation->AgentNavMesh(agent_);
    const Vec3d location = locked_.HasValue() ? locked_.Value() : FollowedLocation(context);
    const bool drawn = navMesh.IsValid() &&
                       DrawTiles(navMesh, location, ReadNavDebuggerConfig(context.world), out);
    AddAgents(context, *navigation, drawn, out);
    AddKeys(context, navigation->AgentCount(), out);
}

void NavMeshDebuggerCategory::ChooseAgent(const GameplayDebuggerContext& context,
                                          NavigationWorldSubsystem& navigation) noexcept {
    if (agent_ >= navigation.AgentCount()) {
        agent_ = 0;
    }

    if (!FollowsTarget(context) || context.target == agentOf_) {
        return;
    }

    agentOf_ = context.target;
    const ObjectHandle movement = context.world.FindComponent<NavMovementComponent>(context.target);
    const auto properties = context.world.With<NavMovementComponent>(
        movement,
        [](NavMovementComponent& value) noexcept { return value.NavAgentPropertiesForPaths(); });
    if (properties) {
        agent_ = navigation.FindAgent(properties.Value()).index;
    }
}

void NavMeshDebuggerCategory::AddAgents(const GameplayDebuggerContext& context,
                                        NavigationWorldSubsystem& navigation, bool drawn,
                                        GameplayDebuggerReport& out) const noexcept {
    const auto addName = [&](usize agent, GameplayDebuggerLine& line) noexcept {
        const Name name = navigation.AgentConfig(agent).name;
        if (name.IsNone()) {
            line.Value("(unnamed)");
            return;
        }

        char buffer[AgentNameBytes];
        FixedStringBuilder text(buffer);
        AppendNameText(context.world, name, text);
        line.Value(text.View());
    };

    const usize count = navigation.AgentCount();
    {
        GameplayDebuggerLine line = out.Line();
        line.Text("Agents: ");
        for (usize agent = 0; agent < count; ++agent) {
            line.Text(agent == 0 ? "" : " | ");
            addName(agent, line);
        }
    }

    GameplayDebuggerLine line = out.Line();
    line.Text("Navmesh: ");
    if (count > 1) {
        line.Text("[").Text(agent_ + 1).Text("/").Text(count).Text("] ");
    }

    addName(agent_, line);
    if (!navigation.AgentNavMesh(agent_).IsValid()) {
        line.Colored(Color::Red(), " (not built)");
    } else if (!drawn) {
        line.Colored(Color::Red(), " (too far from navmesh)");
    }
}

void NavMeshDebuggerCategory::AddKeys(const GameplayDebuggerContext& context, usize agents,
                                      GameplayDebuggerReport& out) const noexcept {
    // 할 일이 없는 키는 쓰지 않는다.
    if (agents > 1) {
        out.Line().Text("[Shift+N] Next agent");
    }

    if (!context.target.IsNull()) {
        out.Line()
            .Text("[Shift+M] Shown around: ")
            .Value(followsPlayer_ ? StringView("player") : StringView("target"));
    }

    GameplayDebuggerLine line = out.Line();
    line.Text("[Shift+L] ");
    if (locked_.HasValue()) {
        const Vec3d& location = locked_.Value();
        line.Text("Locked at ")
            .Value(location.x)
            .Text(", ")
            .Value(location.y)
            .Text(", ")
            .Value(location.z);
    } else {
        line.Text("Not locked");
    }
}

bool NavMeshDebuggerCategory::DrawTiles(const NavMesh& navMesh, const Vec3d& location,
                                        const NavDebuggerConfig& config,
                                        GameplayDebuggerReport& out) noexcept {
    const double tileWidth = static_cast<double>(NavMeshInternal::StateOf(navMesh)->plan.tileWidth);
    // 대각선 끝의 칸까지 닿는 거리다. 0이면 모든 tile이라는 뜻이라 늘 한 칸보다 크다.
    const double reach = (static_cast<double>(config.rings) + 1.0) * tileWidth * math::Sqrt(2.0);
    tiles_.Clear();
    if (!location.IsFinite()) {
        return false;
    }

    if (!navMesh.AppendTileCoordsNear(location, reach, tiles_)) {
        out.MarkIncomplete();
        return true;
    }

    // 가까운 차례이므로 도형이 넘치면 바깥 tile이 빠진다.
    bool drawn = false;
    const Vec3d origin = navMesh.Origin();
    for (const NavTileCoord tile : tiles_) {
        if (IsWithinRings(tile, origin, tileWidth, location, config.rings)) {
            drawn = true;
            DrawTile(navMesh, tile, config.forbidden, out);
        }
    }

    return drawn;
}

void NavMeshDebuggerCategory::DrawTile(const NavMesh& navMesh, NavTileCoord tile, bool forbidden,
                                       GameplayDebuggerReport& out) noexcept {
    NavDebugGeometryOptions parts;
    parts.polygons = false;
    geometry_.Clear();
    if (!navMesh.AppendDebugGeometry(tile, parts, geometry_)) {
        out.MarkIncomplete();
        return;
    }

    const NavAreaTable& areas = navMesh.Areas();
    const Vec3d lift = DebugLift(navMesh, NavDebugDrawOptions{}.offset);
    for (const NavDebugTriangle& triangle : geometry_.triangles) {
        const Vec3d corners[] = {triangle.a + lift, triangle.b + lift, triangle.c + lift};
        out.AddPolygon(Span<const Vec3d>(corners), forbidden && !triangle.passable
                                                       ? NavForbiddenColor
                                                       : areas.DrawColor(triangle.area));
    }

    for (const NavDebugEdge& edge : geometry_.polyEdges) {
        out.AddSegment(edge.start + lift, edge.end + lift, NavPolygonEdgeColor);
    }

    const Color boundaryColor = NavBoundaryColor(areas);
    for (const NavDebugEdge& edge : geometry_.boundaryEdges) {
        out.AddSegment(edge.start + lift, edge.end + lift, boundaryColor);
    }

    for (const NavDebugLink& link : geometry_.links) {
        if (link.startAttached && link.endAttached) {
            AddLinkArc(link, lift,
                       forbidden && !link.passable ? NavForbiddenColor
                                                   : NavLinkColor(areas, link.area),
                       out);
        }
    }
}

} // namespace rocks::navigation
