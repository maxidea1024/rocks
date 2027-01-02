#pragma once

#include <UiCore/PaintList.h>

namespace rocks::ui {

// 지금 쓰는 탭의 표시 줄이 붙는 가장자리다. 탭 줄의 탭은 위, 사이드바 단추는 바깥쪽이다.
enum class CurrentIndicatorEdge : uint8 {
    Top,
    Left,
    Right
};

// 지금 쓰는 탭의 표시 줄을 그린다. 두께는 1이고, 양 끝은 투명하고 가운데가 color다(UE SDockTab·
// STabDrawerButton의 SComplexGradient). 오류는 그리기 기록의 것이다.
Result<void> PaintCurrentTabIndicator(PaintList& list, const Geometry& geometry, LinearColor color,
                                      CurrentIndicatorEdge edge, int32 layer) noexcept;

} // namespace rocks::ui
