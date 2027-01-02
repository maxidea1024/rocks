#pragma once

#include <Inspector/InspectorClassLayout.h>

namespace rocks::editor {

// 엔진 타입의 구획 표를 InspectorDefaultLayoutsOwner 이름으로 등록한다(Docs/Design/RocksStrata 29장
// ST6d32 — UE FDetailCustomizationsModule::RegisterSectionMappings). 오류는 RegisterSections와
// 같다.
Result<void> RegisterDefaultSections(InspectorClassLayouts& layouts) noexcept;

} // namespace rocks::editor
