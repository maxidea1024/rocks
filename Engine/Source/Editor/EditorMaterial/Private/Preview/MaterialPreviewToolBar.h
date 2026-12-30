#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class MenuBuilder;
class ToolBarBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class MaterialPreview;

// 미리보기 툴바(AssetEditor.PreviewToolbar)에 더하는 묶음 이름이다. 공용 View 묶음 앞에 선다.
inline constexpr StringView MaterialPreviewMeshSection = "PreviewMesh";

// 지금 도형의 아이콘을 보이는 콤보 하나를 더한다(Docs/Design/MaterialEditor 6.2절 MED18 — UE
// MaterialEditorViewportToolbarSections). 메뉴는 preview를 약하게 잡는다. allocator는 툴바보다 오래
// 산다. 도형이 바뀌면 preview가 툴바를 다시 짓는다.
//
// 사용 예(툴바 채우기):
//   return AppendMaterialPreviewToolBar(bar, allocator, preview);
Result<void> AppendMaterialPreviewToolBar(ui::ToolBarBuilder& bar, Allocator& allocator,
                                          const SharedPtr<MaterialPreview>& preview) noexcept;

// 콤보 메뉴를 채운다(시험): 도형 다섯(라디오), 구분선, 메시 하위 메뉴(에셋 선택기), 슬롯 하위
// 메뉴다.
Result<void> FillMaterialPreviewMenu(ui::MenuBuilder& menu, Allocator& allocator,
                                     const SharedPtr<MaterialPreview>& preview) noexcept;

} // namespace rocks::editor
