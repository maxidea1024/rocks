#include "NavDebugConfig.h"

#include "NavDebugUnits.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Navigation/NavigationSettings.h>
#include <World/World.h>

namespace rocks::navigation {

namespace {

constexpr NavDebugDrawOptions Defaults;
constexpr double MaxDrawOffset = 1000.0;
constexpr double MaxDrawDistance = 1.0e7;
constexpr double DefaultRebuiltMilliseconds = 200.0;
constexpr double MaxRebuiltMilliseconds = 60000.0;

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

constinit CVar<bool> DrawRebuildingVar =
    cvar::Var("navigation.draw_rebuilding", true)
        .Help("Fills the tiles that wait for a rebuild, are being rebuilt or were just rebuilt "
              "with red.");

constinit CVar<double> DrawRebuiltTimeVar =
    cvar::Var("navigation.draw_rebuilt_time_ms", DefaultRebuiltMilliseconds)
        .Help("How long a rebuilt tile stays red (milliseconds; 0: not at all).")
        .Range(0.0, MaxRebuiltMilliseconds);

constinit CVar<bool> DrawForbiddenVar =
    cvar::Var("navigation.draw_forbidden", Defaults.forbidden)
        .Help("Draws the polygons and links that the default query filter does not pass in "
              "black.");

constinit CVar<bool> DrawBuildTimesVar =
    cvar::Var("navigation.draw_build_times", Defaults.buildTimes)
        .Help("Colors the tiles by how long they took to build (blue: shortest, red: longest).");

constinit CVar<bool> DrawGeometryVar =
    cvar::Var("navigation.draw_geometry", false)
        .Help("Fills the collision geometry that the navigation mesh is built from (worlds that "
              "rebuild at runtime).");

constinit CVar<bool> DrawElementsVar =
    cvar::Var("navigation.draw_elements", false)
        .Help("Draws the bounds of the elements that affect the navigation mesh (worlds that "
              "rebuild at runtime).");

constinit CVar<double> DrawOffsetVar =
    cvar::Var("navigation.draw_offset", Defaults.offset)
        .Help("Height the drawing is raised by (cm; a tenth of the agent radius is added unless "
              "this is 0).")
        .Range(0.0, MaxDrawOffset);

constinit CVar<double> DrawDistanceVar =
    cvar::Var("navigation.draw_distance", Defaults.distance)
        .Help("Horizontal distance from the camera for drawing lines (cm).")
        .Range(0.0, MaxDrawDistance);

constinit CVar<double> DrawFillDistanceVar =
    cvar::Var("navigation.draw_fill_distance", Defaults.fillDistance)
        .Help("Horizontal distance from the camera for filling polygons (cm; 0: no limit).")
        .Range(0.0, MaxDrawDistance);

constinit CVar<bool> DrawTileLabelsVar =
    cvar::Var("navigation.draw_tile_labels", false)
        .Help("Labels the navigation mesh tiles with their coordinates.");

constinit CVar<bool> DrawPolygonLabelsVar =
    cvar::Var("navigation.draw_polygon_labels", false)
        .Help("Labels the navigation mesh polygons with their tile and polygon index.");

constinit CVar<bool> DrawPolygonCostsVar =
    cvar::Var("navigation.draw_polygon_costs", false)
        .Help("Labels the navigation mesh polygons with the travel and entering cost of their "
              "area.");

constinit CVar<bool> DrawPolygonFlagsVar =
    cvar::Var("navigation.draw_polygon_flags", false)
        .Help("Labels the navigation mesh polygons with their flags and the flags of their area.");

constinit CVar<bool> DrawPolygonAreasVar =
    cvar::Var("navigation.draw_polygon_areas", false)
        .Help("Labels the navigation mesh polygons with their area number and lists the areas.");

constinit CVar<bool> DrawBuildTimeLabelsVar =
    cvar::Var("navigation.draw_build_time_labels", false)
        .Help("Labels the navigation mesh tiles with how long they took to build.");

constinit CVar<bool> DrawInformationVar =
    cvar::Var("navigation.draw_information", false)
        .Help("Lists the settings and the state of the navigation mesh on the screen.");

constexpr int32 DefaultDebuggerTiles = 3;
constexpr int32 MaxDebuggerTiles = 9;

constinit CVar<int32> DebuggerTilesVar =
    cvar::Var("navigation.debugger_tiles", DefaultDebuggerTiles)
        .Help("How many navigation mesh tiles the gameplay debugger shows along each side of the "
              "area around the target. Rounds up to an odd number.")
        .Range(int32{1}, MaxDebuggerTiles);

constinit CVar<bool> DebuggerForbiddenVar =
    cvar::Var("navigation.debugger_forbidden", false)
        .Help("Paints what the default filter cannot pass black in the gameplay debugger.");

} // namespace

Result<void> RegisterNavDebugConfig(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("navigation");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(
        DrawVar, DrawAgentVar, DrawPolygonsVar, DrawBoundariesVar, DrawLinksVar, DrawFailedLinksVar,
        DrawPolygonEdgesVar, DrawTriangleEdgesVar, DrawTileBoundsVar, DrawRebuildingVar,
        DrawRebuiltTimeVar, DrawForbiddenVar, DrawBuildTimesVar, DrawGeometryVar, DrawElementsVar,
        DrawOffsetVar, DrawDistanceVar, DrawFillDistanceVar, DrawTileLabelsVar,
        DrawPolygonLabelsVar, DrawPolygonCostsVar, DrawPolygonFlagsVar, DrawPolygonAreasVar,
        DrawBuildTimeLabelsVar, DrawInformationVar, DebuggerTilesVar, DebuggerForbiddenVar);
}

NavDebuggerConfig ReadNavDebuggerConfig(World& world) noexcept {
    int32 tiles = DefaultDebuggerTiles;
    NavDebuggerConfig config;
    if (world.Settings() != nullptr) {
        const auto scope = world.CVarScope();
        tiles = DebuggerTilesVar.Get(scope);
        config.forbidden = DebuggerForbiddenVar.Get(scope);
    }

    // 대상이 가운데 tile에 있게 홀수로 올린다.
    config.rings = tiles / 2;
    return config;
}

NavDebugConfig ReadNavDebugConfig(World& world) noexcept {
    NavDebugConfig config;
    if (world.Settings() == nullptr) {
        return config;
    }

    const auto scope = world.CVarScope();
    config.enabled = DrawVar.Get(scope);
    if (!config.enabled) {
        return config;
    }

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
    options.forbidden = DrawForbiddenVar.Get(scope);
    options.buildTimes = DrawBuildTimesVar.Get(scope);
    config.rebuilding = DrawRebuildingVar.Get(scope);
    config.rebuiltSeconds = DrawRebuiltTimeVar.Get(scope) / MillisecondsPerSecond;
    config.geometry = DrawGeometryVar.Get(scope);
    config.elements = DrawElementsVar.Get(scope);
    config.labels.tiles = DrawTileLabelsVar.Get(scope);
    config.labels.polygonIndices = DrawPolygonLabelsVar.Get(scope);
    config.labels.polygonCosts = DrawPolygonCostsVar.Get(scope);
    config.labels.polygonFlags = DrawPolygonFlagsVar.Get(scope);
    config.labels.polygonAreas = DrawPolygonAreasVar.Get(scope);
    config.labels.buildTimes = DrawBuildTimeLabelsVar.Get(scope);
    config.information = DrawInformationVar.Get(scope);
    return config;
}

} // namespace rocks::navigation
