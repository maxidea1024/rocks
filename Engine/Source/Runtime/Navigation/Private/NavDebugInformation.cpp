#include "NavDebugInformation.h"

#include "NavDebugUnits.h"
#include "NavMeshState.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Navigation/NavMesh.h>
#include <World/Debug/DebugTextBatch.h>

// navigation 화면 요약이다(Docs/Design/Navigation 9.7절). 차례는 UE NavMeshRenderingComponent.cpp와
// 같다.
namespace rocks::navigation {

namespace {

constexpr usize LineBytes = 256;
constexpr double SquareCentimetersPerSquareMeter = 10000.0;
constexpr double SquareMetersPerSquareKilometer = 1.0e6;
constexpr double SampleSquareMeters = 100.0;

StringView GenerationText(NavRuntimeGeneration generation) noexcept {
    switch (generation) {
    case NavRuntimeGeneration::Static:
        return "Static";
    case NavRuntimeGeneration::DynamicModifiersOnly:
        return "DynamicModifiersOnly";
    case NavRuntimeGeneration::Dynamic:
        return "Dynamic";
    }

    return "Unknown";
}

StringView PartitioningText(NavRegionPartitioning partitioning) noexcept {
    switch (partitioning) {
    case NavRegionPartitioning::Watershed:
        return "Watershed";
    case NavRegionPartitioning::Monotone:
        return "Monotone";
    case NavRegionPartitioning::Layers:
        return "Layers";
    }

    return "Unknown";
}

template <class... Args>
void AddFormatted(DebugTextBatch& out, StringView format, const Args&... args) noexcept {
    char buffer[LineBytes];
    FixedStringBuilder line(buffer);
    line.AppendFormat(format, args...);
    out.AddLine(line.View());
}

void AddBuildTimes(const NavMesh::State& state, DebugTextBatch& out) noexcept {
    uint64 shortest = 0;
    uint64 longest = 0;
    double totalMilliseconds = 0.0;
    usize count = 0;
    state.tileBuildNanoseconds.ForEach([&](const uint64&, const uint64& nanoseconds) noexcept {
        shortest = count == 0 ? nanoseconds : math::Min(shortest, nanoseconds);
        longest = math::Max(longest, nanoseconds);
        totalMilliseconds += static_cast<double>(nanoseconds) / NanosecondsPerMillisecond;
        ++count;
    });
    AddFormatted(out, "Timed tiles: {}", count);
    if (count == 0) {
        return;
    }

    const double tileSquareMeters =
        math::Square(static_cast<double>(state.plan.tileWidth)) / SquareCentimetersPerSquareMeter;
    const double perSquareMeter =
        totalMilliseconds / (static_cast<double>(count) * tileSquareMeters);
    AddFormatted(out, "Avg tile build time: {:.2f} ms",
                 totalMilliseconds / static_cast<double>(count));
    AddFormatted(out, "Min: {:.2f} ms  Max: {:.2f} ms",
                 static_cast<double>(shortest) / NanosecondsPerMillisecond,
                 static_cast<double>(longest) / NanosecondsPerMillisecond);
    AddFormatted(out, "Total: {:.3f} s", totalMilliseconds / MillisecondsPerSecond);
    AddFormatted(out, "Time per 100m2: {:.2f} ms", perSquareMeter * SampleSquareMeters);
    AddFormatted(out, "Time per km2: {:.3f} s",
                 perSquareMeter * SquareMetersPerSquareKilometer / MillisecondsPerSecond);
}

} // namespace

void AddNavMeshInformation(const NavMesh& navMesh, const NavDebugInformation& information,
                           DebugTextBatch& out) noexcept {
    if (information.needsRebuild) {
        out.AddLine("*** NAVMESH NEEDS TO BE REBUILT ***");
    }

    AddFormatted(out, "Navmesh of agent {} ({})", information.agent,
                 GenerationText(information.generation));
    if (!navMesh.IsValid()) {
        out.AddLine("No navmesh");
        out.AddLine("");
        return;
    }

    const NavAgentSettings agent = navMesh.Agent();
    const NavMeshGenerationSettings generation = navMesh.Generation();
    AddFormatted(out, "AgentRadius {:.1f}, AgentHeight {:.1f}", static_cast<double>(agent.radius),
                 static_cast<double>(agent.height));
    AddFormatted(out, "CellSize {:.1f}, CellHeight {:.1f}, AgentMaxStepHeight {:.1f}",
                 static_cast<double>(generation.cellSize),
                 static_cast<double>(generation.cellHeight),
                 static_cast<double>(agent.maxStepHeight));
    AddFormatted(out, "Region part {}", PartitioningText(generation.partitioning));
    AddFormatted(out, "Tile count: {}", navMesh.TileCount());
    AddFormatted(out, "Smart links: {}", information.smartLinks);
    if (information.activeTilesOnly) {
        AddFormatted(out, "Active tiles: {}", information.activeTiles);
        AddFormatted(out, "Invoker locations: {}", information.invokers);
    }

    if (information.runningTiles > 0 || information.waitingTiles > 0) {
        // 남은 수에는 짓는 중인 tile도 든다(UE).
        AddFormatted(out, "Tile jobs running/remaining: {} / {}", information.runningTiles,
                     information.runningTiles + information.waitingTiles);
    }

    if (information.buildTimes) {
        AddBuildTimes(*NavMeshInternal::StateOf(navMesh), out);
    }

    out.AddLine("");
}

} // namespace rocks::navigation
