#pragma once

#include <Object/ModuleRegistration.h>

namespace rocks::editor_material_types_test {

// EditorMaterial 모듈 타입을 modules에 등록한다. 모듈 생성 헤더는 손으로 쓴 헤더가 include하지
// 않으므로 정의는 .cpp에 있다. 실패하면 거짓이다.
bool RegisterEditorMaterialTypes(ModuleRegistration& modules) noexcept;

} // namespace rocks::editor_material_types_test
