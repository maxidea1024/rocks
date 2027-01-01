#include "RenderTraceSettings.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks {

namespace render_trace_settings {

inline constexpr bool DefaultEnabled = false;

constinit CVar<bool> EnabledVar =
    cvar::Var("render_trace.enabled", DefaultEnabled)
        .Help("Lets game code ask which physical material a surface material shows at a point; "
              "every request draws and reads back one pixel (UE RenderTrace.Enabled).");

} // namespace render_trace_settings

Result<void> RegisterRenderTraceSettings(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("render_trace");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(render_trace_settings::EnabledVar);
}

bool ReadRenderTraceEnabled() noexcept {
    return config::detail::CurrentBinding().snapshot != nullptr
               ? render_trace_settings::EnabledVar.Get()
               : render_trace_settings::DefaultEnabled;
}

} // namespace rocks
