#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class FontFaceEditorWindow;
class MenuOwnerToken;
class MenuRegistry;

// FontFace 창의 명령을 set에 넣는다(Docs/Design/Font 17.11절). 이미 있는 id는 둔다(모듈을 다시
// 시작해도 같은 셋을 쓴다). 오류: CommandSet::Add의 오류.
Result<void> DefineFontFaceEditorCommands(ui::CommandSet& set) noexcept;

// 툴바(Reimport·Export)와 Asset 메뉴(새 파일 재임포트까지 셋)에 명령을 더한다. 오류: MenuRegistry의
// 오류.
Result<void> AddFontFaceEditorMenus(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept;

// 창 하나의 명령 목록을 만든다. 창이 없어졌거나 Release됐으면 모두 꺼진다. set은 목록이 함께 쥔다.
// 오류: set이 없음 InvalidArgument, 할당 실패.
Result<SharedPtr<ui::CommandList>>
MakeFontFaceEditorCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                              const ui::BindingManager& bindings,
                              const WeakPtr<FontFaceEditorWindow>& window) noexcept;

} // namespace rocks::editor
