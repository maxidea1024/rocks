#include "IdleMovableShadowCVars.h"

#include <Config/CVar.h>
#include <Renderer/IdleMovableShadows.h>

namespace rocks::render {

namespace idle_movable_shadow_cvars_detail {

constexpr IdleMovableShadowSettings Defaults;

constinit CVar<float> SecondsVar =
    cvar::Var("render.shadow.idle_movable_seconds", Defaults.seconds)
        .Help("Game time in seconds after which a Movable mesh that has not moved counts as idle. "
              "Idle meshes are redrawn into cached local shadows every frame for nothing. 0 turns "
              "the check off.")
        .Range(0.0f, 3600.0f);

constinit CVar<int32> DrawsVar =
    cvar::Var("render.shadow.idle_movable_draws", static_cast<int32>(Defaults.draws))
        .Help("Warn once for each scene when idle Movable meshes are redrawn at least this many "
              "times in a frame, counted once for each mesh and shadow view.")
        .Range(1, 1000000);

} // namespace idle_movable_shadow_cvars_detail

Result<void> RegisterIdleMovableShadowCVars(config::ConfigContext& context) noexcept {
    namespace cvars = idle_movable_shadow_cvars_detail;
    if constexpr (IdleMovableShadowsEnabled) {
        return context.Register(cvars::SecondsVar, cvars::DrawsVar);
    } else {
        return Result<void>::Success();
    }
}

IdleMovableShadowSettings IdleMovableShadowSettingsFromCVars() noexcept {
    namespace cvars = idle_movable_shadow_cvars_detail;
    IdleMovableShadowSettings settings;
    if constexpr (IdleMovableShadowsEnabled) {
        settings.seconds = cvars::SecondsVar.Get();
        settings.draws = static_cast<uint32>(cvars::DrawsVar.Get());
    } else {
        settings.seconds = 0.0f;
    }

    return settings;
}

} // namespace rocks::render
