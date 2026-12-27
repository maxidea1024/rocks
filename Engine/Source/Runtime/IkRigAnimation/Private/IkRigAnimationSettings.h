#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 이 모듈의 CVar를 등록한다. 모듈의 RegisterSettings가 설정 파일을 읽기 전에 부른다. 오류: 등록
// 오류 그대로.
ROCKS_IKRIGANIMATION_API Result<void>
RegisterIkRigAnimationSettings(config::ConfigContext& context) noexcept;

// IK Rig 노드가 푸는지다(CVar animation.ik_rig.enabled — Docs/Design/IkRig 5.2절).
bool IsIkRigEnabled() noexcept;

} // namespace rocks
