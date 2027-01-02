#include "HlodConfig.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr int32 DefaultHlodMaxWaitMilliseconds = 2000;
constexpr int32 DefaultHlodMaxQueries = 256;
constexpr int32 HlodMaxWaitBound = 60 * 1000;
constexpr int32 HlodMaxQueriesBound = 1 << 20;
constexpr uint64 HlodNanosecondsPerMillisecond = 1'000'000;

constinit CVar<bool> HlodEnabledVar =
    cvar::Var("hlod.enabled", true)
        .Help("Shows the far stand-ins of streaming cells that are not loaded. When off, the HLOD "
              "cells are not loaded either.");

constinit CVar<bool> HlodTransitionEnabledVar =
    cvar::Var("hlod.transition.enabled", true)
        .Help("Keeps the old picture until the new one can be drawn when a cell and its stand-in "
              "swap. When off, they swap at once.");

constinit CVar<int32> HlodMaxWaitVar =
    cvar::Var("hlod.transition.max_wait_ms", DefaultHlodMaxWaitMilliseconds)
        .Help("Longest time a swap waits for the new picture (milliseconds).")
        .Range(0, HlodMaxWaitBound);

constinit CVar<int32> HlodMaxQueriesVar =
    cvar::Var("hlod.transition.max_queries", DefaultHlodMaxQueries)
        .Help("Components of arriving cells that are checked per frame.")
        .Range(1, HlodMaxQueriesBound);

constinit CVar<bool> HlodShadowsVar =
    cvar::Var("hlod.shadows", true).Help("Lets the far stand-ins cast shadows.");

constinit CVar<int32> HlodDebugVar =
    cvar::Var("hlod.debug", int32{0})
        .Help("Shows how the far stand-ins work (0: off, 1: boxes colored by state, 2: only the "
              "stand-ins and the terrain, 3: only the loaded cells).")
        .Range(0, static_cast<int32>(detail::HlodDebugMode::SourcesOnly));

} // namespace

Result<void> RegisterHlodConfig(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("hlod");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    if (auto added = context.Register(HlodEnabledVar); !added) {
        return added;
    }

    if (auto added = context.Register(HlodTransitionEnabledVar); !added) {
        return added;
    }

    if (auto added = context.Register(HlodMaxWaitVar); !added) {
        return added;
    }

    if (auto added = context.Register(HlodMaxQueriesVar); !added) {
        return added;
    }

    if (auto added = context.Register(HlodShadowsVar); !added) {
        return added;
    }

    return context.Register(HlodDebugVar);
}

HlodConfig ReadHlodConfig(World& world) noexcept {
    HlodConfig config;
    if (world.Settings() == nullptr) {
        return config;
    }

    const auto scope = world.CVarScope();
    config.loadsCells = HlodEnabledVar.Get(scope);
    // 대신이 없는데 대신만 보면 그 땅이 빈다.
    config.debug = config.loadsCells ? static_cast<detail::HlodDebugMode>(HlodDebugVar.Get(scope))
                                     : detail::HlodDebugMode::Off;
    config.transition.enabled =
        config.loadsCells && config.debug != detail::HlodDebugMode::SourcesOnly;
    config.transition.ignoresSources = config.debug == detail::HlodDebugMode::StandInsOnly;
    config.transition.waits = HlodTransitionEnabledVar.Get(scope);
    config.transition.maxWaitNanoseconds =
        static_cast<uint64>(HlodMaxWaitVar.Get(scope)) * HlodNanosecondsPerMillisecond;
    config.transition.maxQueries = static_cast<uint32>(HlodMaxQueriesVar.Get(scope));
    config.shadows = HlodShadowsVar.Get(scope);
    return config;
}

} // namespace rocks
