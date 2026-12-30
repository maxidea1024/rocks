#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 묶음·항목의 자리다(Docs/Design/RocksStrata 25장 STD75 — UE EToolMenuInsertType). 규칙은 UE
// UToolMenu::FindInsertIndex와 같다:
// - Default: First·Default 자리들 뒤, Last 자리들 앞.
// - First: 다른 First 자리들 뒤, 나머지 앞.
// - Last: 맨 끝(다른 Last 자리들 뒤).
// - Before·After: 이름이 target인 것의 앞·뒤(같은 자리 지정끼리는 등록 순서). target이 끝내 없으면
//   Warning 뒤 끝에 둔다(UE 기본 Fallback Insert·Log).
enum class MenuInsertPosition : uint8 {
    Default,
    Before,
    After,
    First,
    Last
};

// 자리 지정이다. target은 Before·After에서만 쓰고 비면 InvalidArgument다(등록부가 복사한다).
//
// 사용 예:
//   MenuInsert{.position = MenuInsertPosition::Before, .target = "Exit"}
struct MenuInsert {
    MenuInsertPosition position = MenuInsertPosition::Default;
    StringView target{};
};

} // namespace rocks::editor
