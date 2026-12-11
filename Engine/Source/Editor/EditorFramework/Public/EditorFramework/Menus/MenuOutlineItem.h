#pragma once

#include <EditorFramework/Menus/MenuEntryDesc.h>

namespace rocks::editor {

// 채운 메뉴의 헤드리스 목록 항목 종류다(MenuRegistry::Outline).
enum class MenuOutlineKind : uint8 {
    // 묶음 시작(name = 묶음 이름).
    Section,
    // 동적 묶음 채우기 자리(name = 묶음 이름 — 채우기는 부르지 않는다).
    DynamicFill,
    // 항목(name = 항목 이름, entry = 종류).
    Entry
};

// 채운 메뉴의 헤드리스 목록 한 줄이다(UE GenerateMenu가 만드는 메뉴 데이터 — 위젯 없이 자리 풀이
// 결과를 본다). name·subMenu는 등록부가 쥔 문자열이며 등록부가 바뀌기 전까지만 쓴다.
struct MenuOutlineItem {
    MenuOutlineKind kind = MenuOutlineKind::Entry;
    StringView name{};
    MenuEntryKind entry = MenuEntryKind::Action;
    StringView subMenu{};
    // 묶음 머리글이다(Section만 — 등록부가 쥔 값, 비어 있을 수 있다. name과 같은 수명).
    const Text* heading = nullptr;
};

} // namespace rocks::editor
