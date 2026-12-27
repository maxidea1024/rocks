#pragma once

#include <Core/Result.h>

namespace rocks::editor {

class MenuOwnerToken;
class MenuRegistry;

// 정적 메시 편집기의 Edit 메뉴에 "Sockets" 묶음(Delete Socket, Duplicate Socket)을 더한다
// (Docs/Design/MeshEditor 16.5절 8 — UE FStaticMeshEditor::ExtendMenu의 FillEditMenu). 명령은 창이
// 준 공용 편집 명령 목록(MeshSocketTools::Commands)에서 찾는다. 오류: 메뉴 등록부의 오류.
Result<void> RegisterMeshSocketMenus(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept;

} // namespace rocks::editor
