#include "IkRigAnimationSettings.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks {

namespace ik_rig_animation_settings {

inline constexpr bool DefaultEnabled = true;

constinit CVar<bool> EnabledVar =
    cvar::Var("animation.ik_rig.enabled", DefaultEnabled)
        .Help("Solves the IK Rig nodes of animation graphs; false passes their input pose through "
              "(UE a.animnode.IKRig.Enable).");

} // namespace ik_rig_animation_settings

Result<void> RegisterIkRigAnimationSettings(config::ConfigContext& context) noexcept {
    // 애니메이션의 다른 모듈이 먼저 더했을 수 있다.
    if (auto region = context.RegisterConsoleRegion("animation");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(ik_rig_animation_settings::EnabledVar);
}

bool IsIkRigEnabled() noexcept {
    // 설정을 묶지 않은 스레드(도구와 시험)는 기본값을 쓴다.
    const bool canRead = config::detail::CurrentBinding().snapshot != nullptr;
    return canRead ? ik_rig_animation_settings::EnabledVar.Get()
                   : ik_rig_animation_settings::DefaultEnabled;
}

} // namespace rocks
