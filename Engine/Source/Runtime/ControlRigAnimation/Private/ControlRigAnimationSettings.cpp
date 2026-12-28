#include "ControlRigAnimationSettings.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks {

namespace control_rig_animation_settings {

inline constexpr bool DefaultEnabled = true;
inline constexpr int32 DefaultMaxInstructions = 1000000;
inline constexpr bool DefaultDraws = false;

constinit CVar<bool> EnabledVar =
    cvar::Var("animation.control_rig.enabled", DefaultEnabled)
        .Help("Runs the Control Rig nodes of animation graphs; false passes their input pose "
              "through (UE a.EnableControlRig).");

constinit CVar<int32> MaxInstructionsVar =
    cvar::Var("animation.control_rig.max_instructions", DefaultMaxInstructions)
        .Range(1000, 100000000)
        .Help("The instructions one event of a control rig may run in one frame. An event that "
              "needs more stops and the node passes its input pose through. Raising it also "
              "retries rigs whose construction stopped.");

constinit CVar<bool> DrawVar = cvar::Var("animation.control_rig.draw", DefaultDraws)
                                   .Help("Shows what the debug nodes of control rigs draw and "
                                         "print, and the result of each rig.");

// 설정을 묶지 않은 스레드(도구와 시험)는 기본값을 쓴다.
bool CanRead() noexcept {
    return config::detail::CurrentBinding().snapshot != nullptr;
}

} // namespace control_rig_animation_settings

Result<void> RegisterControlRigAnimationSettings(config::ConfigContext& context) noexcept {
    // 애니메이션의 다른 모듈이 먼저 더했을 수 있다.
    if (auto region = context.RegisterConsoleRegion("animation");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(control_rig_animation_settings::EnabledVar,
                            control_rig_animation_settings::MaxInstructionsVar,
                            control_rig_animation_settings::DrawVar);
}

bool IsControlRigEnabled() noexcept {
    using namespace control_rig_animation_settings;
    return CanRead() ? EnabledVar.Get() : DefaultEnabled;
}

uint64 MaxControlRigInstructions() noexcept {
    using namespace control_rig_animation_settings;
    return static_cast<uint64>(CanRead() ? MaxInstructionsVar.Get() : DefaultMaxInstructions);
}

bool DrawsControlRigs() noexcept {
    using namespace control_rig_animation_settings;
    return CanRead() ? DrawVar.Get() : DefaultDraws;
}

} // namespace rocks
