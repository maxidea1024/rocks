#pragma once

#include <Core/Result.h>

namespace rocks {

class ModuleRegistration;

} // namespace rocks

namespace rocks::ui::budget {

// 예산 장면 모델 타입을 registration에 등록한다. 결합할 장면의 ObjectRegistry를 만들기 전에 부른다.
// 오류: 이미 등록됨·할당 실패 등 등록 오류 그대로다.
//
// 사용 예:
//   ModuleRegistration modules(types, allocator);
//   auto registered = RegisterBudgetModelTypes(modules);
ROCKS_UIBUDGETMODELS_API Result<void>
RegisterBudgetModelTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks::ui::budget
