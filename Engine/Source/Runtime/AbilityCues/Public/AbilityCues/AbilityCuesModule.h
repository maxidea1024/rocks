#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// AbilityCues 모듈의 리플렉션 타입을 등록한다. 호스트의 타입 등록 표에 넣는다.
ROCKS_ABILITYCUES_API Result<void>
RegisterAbilityCuesTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
