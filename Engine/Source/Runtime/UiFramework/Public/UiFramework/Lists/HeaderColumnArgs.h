#pragma once

#include <Core/Text/StringView.h>
#include <UiCore/StackLayout.h>
#include <UiFramework/Lists/ColumnSortMode.h>
#include <UiFramework/Lists/HeaderColumnSizing.h>

namespace rocks::ui {

// 열 하나의 설정이다(UE SHeaderRow::FColumn::FArguments — 26.5절). id는 행이 칸을 고를 때 쓰는
// 이름(열 안에서 고유), label은 머리 글자(빈 글자면 머리 없음 — 보이기 눈 열처럼), width는 규칙에
// 따라 무게(Fill, 기본 1)나 폭(Fixed·Manual)이다. sortable이면 머리를 눌러 정렬을 요청한다(정렬
// 콜백이 묶였을 때). hideable이면 열 메뉴에서 숨길 수 있다.
struct HeaderColumnArgs {
    StringView id{};
    StringView label{};
    StringView toolTip{};
    HeaderColumnSizing sizing = HeaderColumnSizing::Fill;
    float width = 1.0f;
    float minWidth = 0.0f;
    StackAlignment align = StackAlignment::Start;
    bool sortable = true;
    ColumnSortMode sortMode = ColumnSortMode::None;
    bool hideable = true;
    bool visible = true;
};

} // namespace rocks::ui
