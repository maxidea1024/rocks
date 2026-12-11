#pragma once

#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <ToolElements/PropertyGrid/PropertyGridValueWidth.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/CheckState.h>

namespace rocks {
class Text;
} // namespace rocks

namespace rocks::ui {

// 격자 항목 종류다(Docs/Design/UiToolkit 35.2절). 고급 펼침 행은 격자가 범주마다 스스로 만든다
// (advanced 항목이 있는 범주 — UE FDetailAdvancedDropdownNode).
enum class PropertyGridItemKind : uint8 {
    Category,
    Group,
    Property,
    ArrayHeader,
    ArrayElement
};

// 컨테이너 종류다: 머리 문구("{n} Array element(s)" — Set·Map은 "Set"·"Map")와 원소 행 모양(Map
// 원소 이름은 displayName, Set·Map 원소 메뉴는 Delete만 — UiToolkit 35.15).
enum class PropertyGridContainerKind : uint8 {
    Array,
    Set,
    Map
};

// 격자 항목 하나의 서술이다(원본이 Describe로 채운다 — 35.2절). 문자열은 원본이 쥐고 다음
// Refresh·UpdateItemStates까지 유효해야 한다(격자는 그 뒤에 쓰지 않는다 — 툴팁·메뉴 글자는
// 복사한다).
struct PropertyGridItem {
    // 정체: key는 뷰 안에서 유일하다(0은 안 된다). persistId는 펼침 저장용 안정
    // 이름("Category/Field").
    uint64 key = 0;
    StringView persistId{};
    PropertyGridItemKind kind = PropertyGridItemKind::Property;
    PropertyGridContainerKind containerKind = PropertyGridContainerKind::Array;
    // 배열 머리의 원소 수·배열 원소의 번호다.
    uint32 arrayCount = 0;
    uint32 arrayIndex = 0;
    // 원소 수를 바꿀 수 없는 컨테이너다(UiToolkit 35.14 — 정적 배열): 머리는 더하기·비우기 단추가
    // 없고 원소는 원소 메뉴가 없다.
    bool fixedCount = false;
    // 고급 항목(범주의 "Advanced" 펼침 아래)인지다.
    bool advanced = false;
    // 범주 색 띠(왼쪽 2 px)다.
    Optional<ThemeSlot> categoryColor{};
    // 표시: 이름, 내부 이름(검색·"Copy Internal Name"), 툴팁, 검색용 값 글자·사용자 정의 행 검색
    // 글자.
    StringView displayName{};
    StringView internalName{};
    StringView toolTip{};
    // 툴팁 끝 안내 한 줄이다(원본이 쥔다 — 위 문자열과 같은 수명, null이나 빈 Text면 없음). 행은
    // 툴팁을 "toolTip, 빈 줄, 안내"로 짓는다(Docs/Design/RocksStrata 31장 세부 14 c1 — 설정 화면
    // "Not a user setting").
    const Text* toolTipNote = nullptr;
    StringView valueText{};
    StringView filterText{};
    // 상태: 활성, 편집 조건 체크(있으면 이름 앞 체크 상자 — 꺼짐이면 이름·값 비활성, 섞임
    // Indeterminate은 미정 모양이고 편집 가능 — 35.12절), 기본과
    // 다름(되돌리기 활성), 사용자 정의 되돌리기가 보임(Show Only Modified 판정), 여러 대상 값이
    // 다름("Multiple Values"), 읽기 전용(Paste 비활성).
    bool enabled = true;
    Optional<CheckState> editConditionToggle{};
    bool differsFromDefault = false;
    bool customResetVisible = false;
    bool undetermined = false;
    bool readOnly = false;
    // 값 칸 최소·최대 폭이다(UE ValueContent MinDesiredWidth·MaxDesiredWidth — 35.16절). 값은
    // 이 폭으로 왼쪽에 붙는다. 비우면 종류 기본(배열 머리 PropertyGridContainerValueWidth, Group
    // 0·0, 그 밖 PropertyGridDefaultValueWidth)이다. 음수·무한이면 행 짓기가 InvalidArgument다.
    Optional<PropertyGridValueWidth> valueWidth{};
};

} // namespace rocks::ui
