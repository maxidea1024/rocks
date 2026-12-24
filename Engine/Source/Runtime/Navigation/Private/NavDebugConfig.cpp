#include "NavDebugConfig.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Navigation/NavigationSettings.h>
#include <World/World.h>

namespace rocks::navigation {

namespace {

constexpr NavDebugDrawOptions Defaults;
constexpr double MaxDrawOffset = 1000.0;
constexpr double MaxDrawDistance = 1.0e7;

constinit CVar<bool> DrawVar =
    cvar::Var("navigation.draw", false)
        .Help("Draws the navigation mesh and its links in the world (needs a debug build).");

constinit CVar<int32> DrawAgentVar =
    cvar::Var("navigation.draw_agent", int32{0})
        .Help("Supported agent whose navigation mesh is drawn (-1: all of them).")
        .Range(NavDrawAllAgents, static_cast<int32>(NavMaxSupportedAgents) - 1);

constinit CVar<bool> DrawPolygonsVar =
    cvar::Var("navigation.draw_polygons", Defaults.polygons)
        .Help("Fills the navigation mesh polygons with their area color.");

constinit CVar<bool> DrawBoundariesVar =
    cvar::Var("navigation.draw_boundaries", Defaults.boundaries)
        .Help("Draws the navigation mesh edges that lead nowhere.");

constinit CVar<bool> DrawLinksVar =
    cvar::Var("navigation.draw_links", Defaults.links)
        .Help("Draws the navigation links with both ends on the navigation mesh.");

constinit CVar<bool> DrawFailedLinksVar =
    cvar::Var("navigation.draw_failed_links", Defaults.failedLinks)
        .Help("Also draws the navigation links with an end that found no polygon.");

constinit CVar<bool> DrawPolygonEdgesVar =
    cvar::Var("navigation.draw_polygon_edges", Defaults.polygonEdges)
        .Help("Draws the edges between connected polygons.");

constinit CVar<bool> DrawTriangleEdgesVar =
    cvar::Var("navigation.draw_triangle_edges", Defaults.triangleEdges)
        .Help("Draws every edge of the detail triangles.");

constinit CVar<bool> DrawTileBoundsVar =
    cvar::Var("navigation.draw_tile_bounds", Defaults.tileBounds)
        .Help("Outlines the navigation mesh tiles (gray: the streaming cell is not loaded).");

constinit CVar<double> DrawOffsetVar =
    cvar::Var("navigation.draw_offset", Defaults.offset)
        .Help("Height the drawing is raised by (cm; a tenth of the agent radius is added unless "
              "this is 0).")
        .Range(0.0, MaxDrawOffset);

constinit CVar<double> DrawDistanceVar =
    cvar::Var("navigation.draw_distance", Defaults.distance)
        .Help("Horizontal distance from the camera for drawing lines (cm; the level editor draws "
              "farther lines thin).")
        .Range(0.0, MaxDrawDistance);

constinit CVar<double> DrawFillDistanceVar =
    cvar::Var("navigation.draw_fill_distance", Defaults.fillDistance)
        .Help("Horizontal distance from the camera for filling polygons (cm; 0: no limit).")
        .Range(0.0, MaxDrawDistance);

// 앞에서부터 등록하고 첫 오류에서 멈춘다.
template <class... Vars>
Result<void> RegisterAll(config::ConfigContext& context, Vars&... vars) noexcept {
    Result<void> result = Result<void>::Success();
    (void)((result = context.Register(vars), result.IsOk()) && ...);
    return result;
}

} // namespace

Result<void> RegisterNavDebugConfig(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("navigation");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return RegisterAll(context, DrawVar, DrawAgentVar, DrawPolygonsVar, DrawBoundariesVar,
                       DrawLinksVar, DrawFailedLinksVar, DrawPolygonEdgesVar, DrawTriangleEdgesVar,
                       DrawTileBoundsVar, DrawOffsetVar, DrawDistanceVar, DrawFillDistanceVar);
}

NavDebugConfig ReadNavDebugConfig(World& world) noexcept {
    NavDebugConfig config;
    if (world.Settings() == nullptr) {
        return config;
    }

    const auto scope = world.CVarScope();
    config.enabled = DrawVar.Get(scope);
    config.agent = DrawAgentVar.Get(scope);
    NavDebugDrawOptions& options = config.options;
    options.polygons = DrawPolygonsVar.Get(scope);
    options.boundaries = DrawBoundariesVar.Get(scope);
    options.links = DrawLinksVar.Get(scope);
    options.failedLinks = DrawFailedLinksVar.Get(scope);
    options.polygonEdges = DrawPolygonEdgesVar.Get(scope);
    options.triangleEdges = DrawTriangleEdgesVar.Get(scope);
    options.tileBounds = DrawTileBoundsVar.Get(scope);
    options.offset = DrawOffsetVar.Get(scope);
    options.distance = DrawDistanceVar.Get(scope);
    options.fillDistance = DrawFillDistanceVar.Get(scope);
    options.farLines = world.Kind() == WorldKind::Editor;
    return config;
}

} // namespace rocks::navigation
