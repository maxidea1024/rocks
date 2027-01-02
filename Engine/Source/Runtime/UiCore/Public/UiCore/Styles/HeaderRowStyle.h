#pragma once

#include <UiCore/Styles/SplitterStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 열 머리 모양이다(UE FHeaderRowStyle·FTableColumnHeaderStyle "TableView.Header" — 26.5절). 바탕,
// 열 칸(보통·올림), 정렬 화살표(오름·내림 아이콘, 보조 정렬의 겹 화살표, 크기·글자와 간격), 열 경계
// 분할 막대, 아래 구분선(두께), 칸 높이·가로 여백, 글자 전경색.
struct HeaderRowStyle {
    StyleBrush background{};
    StyleBrush column{};
    StyleBrush columnHovered{};
    VectorImageKey sortAscending{};
    VectorImageKey sortDescending{};
    VectorImageKey secondaryAscending{};
    VectorImageKey secondaryDescending{};
    float sortIconSize = 12.0f;
    float sortIconGap = 4.0f;
    SplitterStyle splitter{};
    StyleBrush separator{};
    float separatorThickness = 2.0f;
    float rowHeight = 24.0f;
    float contentPadding = 3.5f;
    ColorRef foreground{ColorSource::Foreground};
    bool operator==(const HeaderRowStyle&) const noexcept = default;
};

} // namespace rocks::ui
