#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 등록 메뉴의 형식이다(Docs/Design/RocksStrata 25장 STD74 — UE EMultiBoxType의 Menu·MenuBar·
// ToolBar). 메뉴 막대·툴바는 묶음 머리글을 보이지 않는다.
enum class MenuKind : uint8 {
    // 펼침 메뉴(주 메뉴의 하위 메뉴, 문맥 메뉴).
    Menu,
    // 메뉴 막대(하위 메뉴 항목이 막대 메뉴가 된다 — CollectBarMenus).
    MenuBar,
    // 툴바(FillToolBar).
    ToolBar
};

// 메뉴 등록 서술이다. parent가 있으면 채울 때 부모 메뉴부터 합친다(UE RegisterMenu Parent).
// parent 문자열은 등록부가 복사한다.
struct MenuDesc {
    MenuKind kind = MenuKind::Menu;
    StringView parent{};
};

} // namespace rocks::editor
