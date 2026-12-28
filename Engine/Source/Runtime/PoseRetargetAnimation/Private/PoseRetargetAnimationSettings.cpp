#include "PoseRetargetAnimationSettings.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks {

namespace pose_retarget_animation_settings {

inline constexpr bool DefaultEnabled = true;
inline constexpr bool DefaultDraws = false;

constinit CVar<bool> EnabledVar =
    cvar::Var("animation.pose_retarget.enabled", DefaultEnabled)
        .Help("Runs the Pose Retarget nodes of animation graphs; false gives the reference pose, "
              "or the input pose when the node retargets its input.");

constinit CVar<bool> DrawVar =
    cvar::Var("animation.pose_retarget.draw", DefaultDraws)
        .Help("Draws the source and target skeletons, the IK goals and the resting steps of every "
              "Pose Retarget node, as if every skeletal mesh had a component with Draw Retarget "
              "on.");

// 설정을 묶지 않은 스레드(도구와 시험)는 기본값을 쓴다.
bool CanRead() noexcept {
    return config::detail::CurrentBinding().snapshot != nullptr;
}

} // namespace pose_retarget_animation_settings

Result<void> RegisterPoseRetargetAnimationSettings(config::ConfigContext& context) noexcept {
    // 애니메이션의 다른 모듈이 먼저 더했을 수 있다.
    if (auto region = context.RegisterConsoleRegion("animation");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(pose_retarget_animation_settings::EnabledVar,
                            pose_retarget_animation_settings::DrawVar);
}

bool IsPoseRetargetEnabled() noexcept {
    using namespace pose_retarget_animation_settings;
    return CanRead() ? EnabledVar.Get() : DefaultEnabled;
}

bool DrawsAllPoseRetargets() noexcept {
    using namespace pose_retarget_animation_settings;
    return CanRead() ? DrawVar.Get() : DefaultDraws;
}

} // namespace rocks
