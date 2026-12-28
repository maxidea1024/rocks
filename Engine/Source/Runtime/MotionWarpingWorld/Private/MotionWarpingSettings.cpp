#include "MotionWarpingSettings.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks {

namespace motion_warping_settings {

inline constexpr bool DefaultEnabled = true;
inline constexpr bool DefaultDebugDraw = false;
inline constexpr double DefaultPathMilliseconds = 1000.0;
inline constexpr double LongestPathMilliseconds = 60000.0;
inline constexpr double MillisecondsPerSecond = 1000.0;

// 서버와 클라이언트가 다르게 움직이지 않게 서버의 값을 쓴다.
constinit CVar<bool> EnabledVar =
    cvar::Var("motion_warping.enabled", DefaultEnabled)
        .Help("Warps root motion to its targets; false moves actors as animated (UE "
              "a.MotionWarping.Disable).")
        .Cheat()
        .Replicated();

constinit CVar<bool> DebugDrawVar =
    cvar::Var("motion_warping.debug_draw", DefaultDebugDraw)
        .Help("Draws the paths and targets of every motion warping component, as if each had Draw "
              "Warps on.");

constinit CVar<double> PathMillisecondsVar =
    cvar::Var("motion_warping.debug_draw_ms", DefaultPathMilliseconds)
        .Help("Game time that a drawn motion warping path stays visible, in milliseconds.")
        .Range(0.0, LongestPathMilliseconds);

// 설정을 묶지 않은 스레드(도구와 시험)는 기본값을 쓴다.
bool CanRead() noexcept {
    return config::detail::CurrentBinding().snapshot != nullptr;
}

} // namespace motion_warping_settings

Result<void> RegisterMotionWarpingSettings(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("motion_warping");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(motion_warping_settings::EnabledVar,
                            motion_warping_settings::DebugDrawVar,
                            motion_warping_settings::PathMillisecondsVar);
}

bool IsMotionWarpingEnabled() noexcept {
    return motion_warping_settings::CanRead() ? motion_warping_settings::EnabledVar.Get()
                                              : motion_warping_settings::DefaultEnabled;
}

bool DrawsAllMotionWarps() noexcept {
    return motion_warping_settings::CanRead() ? motion_warping_settings::DebugDrawVar.Get()
                                              : motion_warping_settings::DefaultDebugDraw;
}

double MotionWarpPathSeconds() noexcept {
    const double milliseconds = motion_warping_settings::CanRead()
                                    ? motion_warping_settings::PathMillisecondsVar.Get()
                                    : motion_warping_settings::DefaultPathMilliseconds;
    return milliseconds / motion_warping_settings::MillisecondsPerSecond;
}

} // namespace rocks
