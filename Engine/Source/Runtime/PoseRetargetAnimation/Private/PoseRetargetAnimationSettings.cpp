#include "PoseRetargetAnimationSettings.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks {

namespace pose_retarget_animation_settings {

inline constexpr bool DefaultEnabled = true;

constinit CVar<bool> EnabledVar =
    cvar::Var("animation.pose_retarget.enabled", DefaultEnabled)
        .Help("Runs the Pose Retarget nodes of animation graphs; false gives the reference pose, "
              "or the input pose when the node retargets its input.");

} // namespace pose_retarget_animation_settings

Result<void> RegisterPoseRetargetAnimationSettings(config::ConfigContext& context) noexcept {
    // 애니메이션의 다른 모듈이 먼저 더했을 수 있다.
    if (auto region = context.RegisterConsoleRegion("animation");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(pose_retarget_animation_settings::EnabledVar);
}

bool IsPoseRetargetEnabled() noexcept {
    // 설정을 묶지 않은 스레드(도구와 시험)는 기본값을 쓴다.
    return config::detail::CurrentBinding().snapshot != nullptr
               ? pose_retarget_animation_settings::EnabledVar.Get()
               : pose_retarget_animation_settings::DefaultEnabled;
}

} // namespace rocks
