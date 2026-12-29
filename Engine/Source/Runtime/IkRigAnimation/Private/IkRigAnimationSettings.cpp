#include "IkRigAnimationSettings.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks {

namespace ik_rig_animation_settings {

inline constexpr bool DefaultEnabled = true;
inline constexpr bool DefaultDrawsGoals = false;

constinit CVar<bool> EnabledVar =
    cvar::Var("animation.ik_rig.enabled", DefaultEnabled)
        .Help("Solves the IK Rig nodes of animation graphs; false passes their input pose through "
              "(UE a.animnode.IKRig.Enable).");

constinit CVar<bool> DrawGoalsVar =
    cvar::Var("animation.ik_rig.draw_goals", DefaultDrawsGoals)
        .Help("Draws the goals of every IK rig component, as if each had Draw Goals on.");

// 설정을 묶지 않은 스레드(도구와 시험)는 기본값을 쓴다.
bool CanRead() noexcept {
    return config::detail::CurrentBinding().snapshot != nullptr;
}

} // namespace ik_rig_animation_settings

Result<void> RegisterIkRigAnimationSettings(config::ConfigContext& context) noexcept {
    // 애니메이션의 다른 모듈이 먼저 더했을 수 있다.
    if (auto region = context.RegisterConsoleRegion("animation");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(ik_rig_animation_settings::EnabledVar,
                            ik_rig_animation_settings::DrawGoalsVar);
}

bool IsIkRigEnabled() noexcept {
    return ik_rig_animation_settings::CanRead() ? ik_rig_animation_settings::EnabledVar.Get()
                                                : ik_rig_animation_settings::DefaultEnabled;
}

bool DrawsAllIkGoals() noexcept {
    return ik_rig_animation_settings::CanRead() ? ik_rig_animation_settings::DrawGoalsVar.Get()
                                                : ik_rig_animation_settings::DefaultDrawsGoals;
}

} // namespace rocks
