#pragma once

#include <Core/Math/Vector4.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 차트 배치 스타일의 등록 이름이다(Rocks 이름 — UE Insights 차트는 각 위젯 안 상수).
inline constexpr StringView ChartStyleName = "Chart";
// 단계 밖 값이다(Docs/Design/UiToolkit 30.4절). 그림 영역 바깥 칸(왼쪽 y 축 글자 52·위 범례 줄
// 20·오른쪽 0·아래 x 축 글자 22 — 글자 칸 크기), 범례 항목 사이 10, 판독 판 가로 안 여백 6.
inline constexpr Vec4 ChartPlotMargin{52.0f, 20.0f, 0.0f, 22.0f};
inline constexpr float ChartLegendSpacing = 10.0f;
inline constexpr float ChartReadoutPaddingX = 6.0f;

// 차트 여백이다(Docs/Design/UiToolkit 42.7절 UWS4c — XYChart·판독 오버레이·범례 항목·FlameChart).
// 멤버 기본값이 곧 기본 스타일이다(DefaultChartStyle과 같다). 괄호는 기본 단계 값이다.
struct ChartStyle {
    // 그림 영역 바깥 칸(왼쪽·위·오른쪽·아래 — 단계 밖)이다.
    Vec4 plotMargin = ChartPlotMargin;
    // 축 글자와 그림 영역 사이다(4 — small, x 축 글자는 그 반).
    float axisLabelGap = 4.0f;
    // 범례 항목 사이(10 — 단계 밖)와 범례 선 견본·글자 사이(4 — small)다.
    float legendSpacing = ChartLegendSpacing;
    float legendSwatchGap = 4.0f;
    // 판독 판 안 여백(가로 6 — 단계 밖, 세로 4 — small)과 판·커서·그림 영역 위 사이(8 — medium)다.
    Vec4 readoutPadding{ChartReadoutPaddingX, 4.0f, ChartReadoutPaddingX, 4.0f};
    float readoutGap = 8.0f;
    // 불꽃 상자·제목·트랙 이름 글자 왼쪽 들여쓰기다(2 — xxSmall, UE EventX1 + 2·자를 폭 EventW −
    // 2).
    float flameTextIndent = 2.0f;
    bool operator==(const ChartStyle&) const noexcept = default;
};

} // namespace rocks::ui
