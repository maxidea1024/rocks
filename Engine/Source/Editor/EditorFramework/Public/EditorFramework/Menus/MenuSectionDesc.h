#pragma once

#include <EditorFramework/Menus/MenuInsert.h>

#include <Localization/Text.h>

namespace rocks::editor {

// 묶음 서술이다(Docs/Design/RocksStrata 25장 STD75 — UE UToolMenu::AddSection). 같은 메뉴 같은
// 이름 묶음은 하나다: 먼저 만든 것이 자리를 정하고, 나중 것은 비어 있던 머리글만 채운다. name은
// 비어도 되고(이름 없는 묶음 — 자리 대상이 될 수 없다) 등록부가 복사한다. heading이 비어 있지
// 않으면 펼침 메뉴에서 묶음 제목이 된다(메뉴 막대·툴바는 보이지 않는다).
struct MenuSectionDesc {
    StringView name{};
    Text heading{};
    MenuInsert insert{};
};

} // namespace rocks::editor
