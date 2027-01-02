#pragma once

#include <Core/Result.h>

namespace rocks {

class ModuleLease;

} // namespace rocks

namespace rocks::editor {

class MenuOwnerToken;
class MenuRegistry;
class MeshModelingWindows;

// 스킨 메시 편집기의 툴바에 "Enable Editing Tools" 단추를 더한다(Docs/Design/MeshModeling 4.2절).
// 단추는 자기 창의 확장을 windows에서 찾는다. owner를 놓으면 단추도 빠진다. windows는 owner보다
// 오래 산다. 오류: 메뉴 등록의 오류.
Result<MenuOwnerToken> AddMeshModelingToolBar(MenuRegistry& menus,
                                              const MeshModelingWindows& windows,
                                              const ModuleLease& lease) noexcept;

} // namespace rocks::editor
