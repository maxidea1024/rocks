#pragma once

#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <ToolElements/PropertyGrid/PropertyGridValueWidth.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/CheckState.h>

namespace rocks::ui {

// 격자 항목의 표시 문구 칸이다(Docs/Design/Localization 6.2절 "LZ5a3 구현 규칙" — LZ5a3a). 격자는
// 항목을 값으로 복사하므로 복사가 Text를 Clone한다(참조 계수 — 할당 없음). 원본은 Describe 때
// 자기가 쥔 Text의 Clone이나 코드 문구(Loc)를 넣는다.
//
// 사용 예:
//   out.displayName = node.name.Clone();                          // 메타데이터 Text
//   out.displayName = Loc("MyTool.Grid.Transform", "Transform");  // 코드 문구
//   if (!item.displayName.text.IsEmpty()) { ... }
struct PropertyGridText {
    PropertyGridText() noexcept = default;
    // Text·코드 문구에서 바로 만든다(`out.displayName = Loc(...)`).
    PropertyGridText(Text value) noexcept : text(Move(value)) {
    }

    PropertyGridText(const TextLiteral& literal) noexcept : text(literal) {
    }

    PropertyGridText(const PropertyGridText& other) noexcept : text(other.text.Clone()) {
    }

    PropertyGridText& operator=(const PropertyGridText& other) noexcept {
        if (this != &other) {
            text = other.text.Clone();
        }

        return *this;
    }

    PropertyGridText(PropertyGridText&&) noexcept = default;
    PropertyGridText& operator=(PropertyGridText&&) noexcept = default;

    Text text;
};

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
    // 원본에 자식이 있어도 펼침 화살표와 자식 행을 두지 않는다. 값 칸이 자식을 모두 보이는
    // 행이다(Transform의 Location·Rotation·Scale — UE 사용자 정의 행).
    bool hidesChildren = false;
    // 고급 항목(범주의 "Advanced" 펼침 아래)인지다.
    bool advanced = false;
    // 범주 색 띠(왼쪽 2 px)다.
    Optional<ThemeSlot> categoryColor{};
    // 표시: 이름·툴팁은 Text다(행 label·툴팁이 그대로 쓰고 언어를 바꾸면 다시 푼다. 빈 툴팁은 툴팁
    // 없음 — Docs/Design/Localization 6.2절 "LZ5a3 구현 규칙"). 검색·"Copy Display Name"·접근성
    // 이름은 행 label과 같은 언어 문맥으로 푼 글자다. 내부 이름(검색·"Copy Internal Name" — 영어
    // 도구 이름이라 번역 화면에서도 찾는다), 검색용 값 글자·사용자 정의 행 검색 글자는 문자열이다.
    PropertyGridText displayName{};
    // 이름 아래에 흐리게 보이는 글이다(여러 줄이 된다). 비면 없다. 검색하지 않는다.
    PropertyGridText nameNote{};
    // 값에 고칠 것이 있을 때 이름과 값 아래에 경고 아이콘과 함께 보이는 글이다. 행 전체 폭을 쓰고,
    // 길면 줄을 바꾸며 행이 높아진다. 이름 칸이나 행 전체를 원본이 만든 행과 배열 원소의 행에도
    // 보인다(범주에는 없다 — Docs/Design/UiToolkit 35.21절). 비면 없다. 검색하지 않는다.
    PropertyGridText nameWarning{};
    // nameWarning이 오류인가다(값을 아예 쓸 수 없다). 아이콘과 글의 색이 다르다.
    bool nameWarningIsError = false;
    // 이름을 흐리게 그린다. 고칠 수 있지만 지금은 쓰이지 않는 값이다. 꺼진 항목과 다르다.
    bool subduedName = false;
    StringView internalName{};
    PropertyGridText toolTip{};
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
    // 그 체크 상자의 툴팁이다(원본이 쥔다 — toolTipNote와 같은 수명, null이나 빈 Text면 없음).
    const Text* editConditionToolTip = nullptr;
    // 읽기 전용 행에서도 체크 상자와 되돌리기를 누를 수 있는지다. 체크 상자가 그 잠금을 여닫는
    // 행에 쓴다(지형 region의 덮어쓰기 — 35.18절). 값 칸은 그대로 잠긴다.
    bool editConditionWhenReadOnly = false;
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
