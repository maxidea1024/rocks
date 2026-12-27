#pragma once

#include <Core/Result.h>

namespace rocks {

class ModuleRegistration;

// 이 모듈의 리플렉션 타입을 등록한다. 시험과 도구가 엔진 없이 타입을 등록할 때 쓴다. 엔진은 모듈
// 타입 등록기로 자동 등록한다.
ROCKS_ANIMATIONGRAPH_API Result<void>
RegisterAnimationGraphTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
