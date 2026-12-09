#pragma once

#include <EditorFramework/Menus/MenuFillContext.h>

#include <Core/Delegate.h>

namespace rocks::ui {
class MenuBuilder;
class ToolBarBuilder;
} // namespace rocks::ui

namespace rocks::editor {

// 펼침 메뉴 동적 묶음 채우기다. 실패를 돌려주면 Warning 뒤 그 묶음만 빠진다.
using MenuDynamicFill = Delegate<Result<void>(ui::MenuBuilder&, const MenuFillContext&)>;
// 툴바 동적 묶음 채우기다.
using ToolBarDynamicFill = Delegate<Result<void>(ui::ToolBarBuilder&, const MenuFillContext&)>;

// 동적 묶음 채우기 둘이다(Docs/Design/RocksStrata 25장 STD77 — UE AddDynamicSection). 채울 때마다
// 메뉴 형식에 맞는 쪽을 부른다(Fill은 menu, FillToolBar는 toolBar). 맞는 쪽이 묶여 있지 않으면
// Warning 뒤 그 묶음만 빠진다. 채우기 안에서 등록부를 바꾸지 못한다(Busy).
struct MenuSectionFill {
    MenuDynamicFill menu{};
    ToolBarDynamicFill toolBar{};
};

} // namespace rocks::editor
