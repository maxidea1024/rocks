#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 이 모듈의 CVar를 등록한다(Docs/Design/ControlRig 11.9절). 모듈의 RegisterSettings가 설정 파일을
// 읽기 전에 부른다. 오류: 등록 오류 그대로.
ROCKS_CONTROLRIGANIMATION_API Result<void>
RegisterControlRigAnimationSettings(config::ConfigContext& context) noexcept;

// Control Rig 노드가 실행하는지다(CVar animation.control_rig.enabled).
bool IsControlRigEnabled() noexcept;

// 이벤트 하나가 돌 수 있는 명령의 수다(CVar animation.control_rig.max_instructions).
uint64 MaxControlRigInstructions() noexcept;

// 디버그 노드가 그린 것을 보이는지다(CVar animation.control_rig.draw).
bool DrawsControlRigs() noexcept;

} // namespace rocks
