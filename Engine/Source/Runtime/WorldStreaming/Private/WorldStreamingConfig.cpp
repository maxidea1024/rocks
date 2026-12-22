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

uint64 ToNanoseconds(double milliseconds) noexcept {
    return static_cast<uint64>(milliseconds * NanosecondsPerMillisecond);
}

} // namespace

Result<void> RegisterWorldStreamingConfig(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("world_streaming");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    if (auto loading = context.Register(MaxLoadingCellsVar); !loading) {
        return loading;
    }

    return context.Register(AdoptBudgetVar);
}

WorldStreamingLimits ReadWorldStreamingLimits(World& world) noexcept {
    if (world.Settings() == nullptr) {
        return {static_cast<uint32>(DefaultMaxLoadingCells),
                ToNanoseconds(DefaultAdoptMilliseconds)};
    }

    return {static_cast<uint32>(MaxLoadingCellsVar.Get(world.CVarScope())),
            ToNanoseconds(AdoptBudgetVar.Get(world.CVarScope()))};
}

} // namespace rocks
