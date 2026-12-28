#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 이 모듈의 CVar를 등록한다. 모듈의 RegisterSettings가 설정 파일을 읽기 전에 부른다. 오류: 등록
// 오류 그대로.
ROCKS_POSERETARGETANIMATION_API Result<void>
RegisterPoseRetargetAnimationSettings(config::ConfigContext& context) noexcept;

// Pose Retarget 노드가 옮기는지다(CVar animation.pose_retarget.enabled — Docs/Design/PoseRetarget
// 5.3절).
bool IsPoseRetargetEnabled() noexcept;

// 컴포넌트가 고르지 않은 메시까지 모두 그리는지다(CVar animation.pose_retarget.draw).
bool DrawsAllPoseRetargets() noexcept;

} // namespace rocks
