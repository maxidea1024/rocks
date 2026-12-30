#pragma once

#include <UiCore/Element.h>

namespace rocks::ui {

// 픽셀 비교 장면의 그리기 함수다(Docs/Design/UiToolkit 49.4절 UO3a). geometry는 캔버스 요소의
// 배치(받은 영역 전체), layer는 요소의 그리기 층이다. 실패는 PaintList 기록 오류다.
using PixelPaint = Result<void> (*)(const Geometry& geometry, PaintList& list,
                                    int32 layer) noexcept;

// 받은 영역에 그리기 함수 하나를 부르는 장면 요소다(UO3a 장면이 둥근 상자·선·SVG를 정한 자리에
// 직접 기록한다). 원하는 크기는 0이고(부모 Overlay가 영역을 준다) 맞힘이 없다.
//
// 사용 예:
//   auto canvas = SharedPtr<PixelCanvas>::TryMake(allocator, allocator, &PaintBoxes);
class PixelCanvas final : public Element {
    ROCKS_UI_ELEMENT(PixelCanvas, Element)

public:
    // paint는 null이 아니어야 한다(null이면 그리지 않는다).
    PixelCanvas(Allocator& allocator, PixelPaint paint) noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    PixelPaint paint_;
};

} // namespace rocks::ui
