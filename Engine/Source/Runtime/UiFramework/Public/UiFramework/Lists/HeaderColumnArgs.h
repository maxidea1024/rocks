#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/StackLayout.h>
#include <UiFramework/Lists/ColumnSortMode.h>
#include <UiFramework/Lists/HeaderColumnSizing.h>

namespace rocks::ui {

// 열 하나의 설정이다(UE SHeaderRow::FColumn::FArguments — 26.5절). id는 행이 칸을 고를 때 쓰는
// 이름(열 안에서 고유), label은 머리 글자(빈 문구면 머리 없음 — 보이기 눈 열처럼, 언어가 바뀌면
// 다시 푼다 — Docs/Design/Localization 9.2b절 LZ2b4a), toolTip은 머리 툴팁 문구, width는 규칙에
// 따라 무게(Fill, 기본 1)나 폭(Fixed·Manual)이다. sortable이면 머리를 눌러 정렬을 요청한다(정렬
// 콜백이 묶였을 때). hideable이면 열 메뉴에서 숨길 수 있다.
struct HeaderColumnArgs {
    StringView id{};
    Text label{};
    Text toolTip{};
    HeaderColumnSizing sizing = HeaderColumnSizing::Fill;
    float width = 1.0f;
    float minWidth = 0.0f;
    StackAlignment align = StackAlignment::Start;
    bool sortable = true;
    ColumnSortMode sortMode = ColumnSortMode::None;
    bool hideable = true;
    bool visible = true;
    // 머리 칸에 글자 대신 둘 요소다(UE SHeaderRow::Column HeaderContent — 41.3절 a3b, 예:
    // CheckBoxList의 모두 체크 상자). 있으면 label은 머리에 그리지 않고 열 메뉴 이름으로만 쓴다.
    // 요소는 다른 트리에 없어야 한다(있으면 AddColumn이 그 추가 오류를 돌려준다).
    SharedPtr<Element> content{};
};

} // namespace rocks::ui
