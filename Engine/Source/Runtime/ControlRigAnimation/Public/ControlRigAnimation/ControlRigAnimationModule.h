#pragma once

#include <Core/Result.h>

namespace rocks {

class ModuleRegistration;
struct AnimationNodeType;

// 이 모듈의 리플렉션 타입을 등록한다. 시험과 도구가 엔진 없이 타입을 등록할 때 쓴다. 엔진은 모듈
// 타입 등록기로 자동 등록한다.
ROCKS_CONTROLRIGANIMATION_API Result<void>
RegisterControlRigAnimationTypes(ModuleRegistration& registration) noexcept;

// Control Rig 노드의 서술이다(ControlRigNodeKey). 모듈이 시작할 때 EngineAnimationNodes()에
// 등록한다. 자기 등록표를 만드는 시험이 부른다.
//
//   auto registered = nodes.Register(ControlRigAnimationNodeType(), ModuleLease());
ROCKS_CONTROLRIGANIMATION_API const AnimationNodeType& ControlRigAnimationNodeType() noexcept;

} // namespace rocks
