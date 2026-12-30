#pragma once

#include <Core/Result.h>

namespace rocks::editor {

class MenuOwnerToken;
class MenuRegistry;
class MeshEditorRegistration;

// 메시 편집기 미리보기 툴바의 LOD 묶음이다(Docs/Design/MeshEditor 13.4절 3 — UE
// UnrealEd::CreatePreviewLODSelectionSubmenu). 미리보기 툴바 메뉴(AssetEditor.PreviewToolbar)는
// 모든 에셋 편집기가 함께 쓰므로, 채울 때 문맥의 viewport로 메시 창을 찾고 없으면 비워 둔다. 고른
// 값은 창의 MeshPreviewState에 둔다. UI 스레드 전용이다.

// 묶음을 View(Camera · View Modes · Show) 바로 뒤에 더한다. windows는 owner보다 오래 산다. 오류:
// 메뉴 등록부의 오류.
//
// 사용 예:
//   if (auto added = RegisterMeshPreviewToolBar(menus, owner, windows); !added) { return added; }
Result<void> RegisterMeshPreviewToolBar(MenuRegistry& menus, const MenuOwnerToken& owner,
                                        const MeshEditorRegistration& windows) noexcept;

} // namespace rocks::editor
