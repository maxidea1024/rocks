#pragma once

#include <Core/Result.h>

namespace rocks::editor {

class InspectorValueEditors;

// MaterialMaskValue 행을 체크 넷(R, G, B, A)의 칸 하나로 보이게 등록한다(Docs/Design/MaterialEditor
// 15.5절 — UE Static Component Mask 줄). 주인 이름은 MaterialReferenceCellOwner다. 오류:
// InspectorValueEditors::RegisterStruct의 오류.
//
// 사용 예(모듈 Startup):
//   if (auto cell = RegisterMaterialMaskCell(inspector->ValueEditors()); !cell) { return cell; }
Result<void> RegisterMaterialMaskCell(InspectorValueEditors& editors) noexcept;

} // namespace rocks::editor
