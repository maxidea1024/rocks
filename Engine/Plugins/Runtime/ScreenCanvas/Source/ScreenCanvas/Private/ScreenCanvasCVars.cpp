#include "ScreenCanvasCVars.h"

#include <Config/CVar.h>
#include <Config/CVarAccess.h>
#include <Config/ConfigContext.h>
#include <Core/Error.h>

namespace rocks {

namespace {

constinit cvar::CVar<bool> ShowHitAreasVar =
    cvar::Var("screen_canvas.show_hit_areas", false)
        .Help("Outlines the areas of the screen canvas that the mouse or a finger can press, with "
              "their names. The ones under a pointer are red.");

} // namespace

Result<void> RegisterScreenCanvasCVars(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("screen_canvas");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(ShowHitAreasVar);
}

bool ScreenCanvasShowsHitAreas() noexcept {
    return ShowHitAreasVar.Get();
}

} // namespace rocks
