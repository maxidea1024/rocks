#include "WorldStreamingConfig.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <World/World.h>

namespace rocks {

namespace {

// UE wp.Runtime.MaxLoadingStreamingCells의 기본값이다.
constexpr int32 DefaultMaxLoadingCells = 4;
// UE s.LevelStreamingActorsUpdateTimeLimit의 기본값(ms)이다.
constexpr double DefaultAdoptMilliseconds = 5.0;
constexpr double NanosecondsPerMillisecond = 1000000.0;
constexpr int32 MaxLoadingCellsBound = 1 << 20;
constexpr double MaxAdoptMilliseconds = 1000.0;

constinit CVar<int32> MaxLoadingCellsVar =
    cvar::Var("world_streaming.max_loading_cells", DefaultMaxLoadingCells)
        .Help("Streaming cells that load at the same time (0 means unlimited).")
        .Range(0, MaxLoadingCellsBound);

constinit CVar<double> AdoptBudgetVar =
    cvar::Var("world_streaming.adopt_budget_ms", DefaultAdoptMilliseconds)
        .Help("Game thread time per frame for preparing streaming cells and "
              "adding them to the "
              "world (milliseconds; at least one cell always gets in, 0 means "
              "unlimited).")
        .Range(0.0, MaxAdoptMilliseconds);

// UE wp.Runtime.SlowStreamingRatio·BlockOnSlowStreamingRatio의 기본값이다.
constexpr double DefaultSlowRatio = 0.25;
constexpr double DefaultBlockRatio = 0.25;

constinit CVar<double> SlowRatioVar =
    cvar::Var("world_streaming.slow_ratio", DefaultSlowRatio)
        .Help("Streaming counts as critical when a source is closer to a missing cell than this "
              "fraction of its range.")
        .Range(0.0, 1.0);

constinit CVar<double> BlockRatioVar =
    cvar::Var("world_streaming.block_ratio", DefaultBlockRatio)
        .Help("The game waits for a missing cell when a blocking source is closer to it than this "
              "fraction of its range (grids with Block On Slow Streaming only).")
        .Range(0.0, 1.0);

constinit CVar<bool> BlockOnSlowVar =
    cvar::Var("world_streaming.block_on_slow", true)
        .Help("Lets the game wait when streaming falls behind on grids that ask for it.");

constinit CVar<int32> DrawVar =
    cvar::Var("world_streaming.draw", int32{0})
        .Help("Draws the streaming cells in the world (0: off, 1: cell bounds colored by state, "
              "2: cell contents and streaming source ranges as well).")
        .Range(0, static_cast<int32>(detail::StreamingDebugDrawMode::CellsAndSources));

uint64 ToNanoseconds(double milliseconds) noexcept {
    return static_cast<uint64>(milliseconds * NanosecondsPerMillisecond);
}

} // namespace

Result<void> RegisterWorldStreamingConfig(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("world_streaming");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    if (auto added = context.Register(MaxLoadingCellsVar); !added) {
        return added;
    }

    if (auto added = context.Register(AdoptBudgetVar); !added) {
        return added;
    }

    if (auto added = context.Register(SlowRatioVar); !added) {
        return added;
    }

    if (auto added = context.Register(BlockRatioVar); !added) {
        return added;
    }

    if (auto added = context.Register(BlockOnSlowVar); !added) {
        return added;
    }

    return context.Register(DrawVar);
}

WorldStreamingLimits ReadWorldStreamingLimits(World& world) noexcept {
    if (world.Settings() == nullptr) {
        return {static_cast<uint32>(DefaultMaxLoadingCells),
                ToNanoseconds(DefaultAdoptMilliseconds),
                {DefaultSlowRatio, DefaultBlockRatio},
                true};
    }

    const auto scope = world.CVarScope();
    return {static_cast<uint32>(MaxLoadingCellsVar.Get(scope)),
            ToNanoseconds(AdoptBudgetVar.Get(scope)),
            {SlowRatioVar.Get(scope), BlockRatioVar.Get(scope)},
            BlockOnSlowVar.Get(scope)};
}

detail::StreamingDebugDrawMode ReadStreamingDebugDrawMode(World& world) noexcept {
    return world.Settings() == nullptr
               ? detail::StreamingDebugDrawMode::Off
               : static_cast<detail::StreamingDebugDrawMode>(DrawVar.Get(world.CVarScope()));
}

} // namespace rocks
