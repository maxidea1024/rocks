#pragma once

#include <Core/Math/Interval.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <ToolElements/Editing/ViewRange.h>

namespace rocks::ui {

// 곡선 화면의 시간·값과 픽셀을 서로 바꾼다(Docs/Design/UiToolkit 53.12.3절 — UE
// FCurveEditorScreenSpace). 픽셀 (0, 0)은 왼쪽 위이고 값은 위로 갈수록 크다.
//
// 사용 예:
//   CurveSpace space;
//   (void)space.SetView({0, 10}, {-1, 1});
//   space.SetSize({800, 200});
//   const Vec2 at = space.ToPixel(5, 0);   // (400, 100)
class ROCKS_TOOLELEMENTS_API CurveSpace {
public:
    const Interval<double>& Time() const noexcept {
        return time_;
    }

    const Interval<double>& Value() const noexcept {
        return value_;
    }

    Vec2 Size() const noexcept {
        return size_;
    }

    // 보이는 범위다. ViewRangeLimit 안으로 자르고 ViewRangeMinimumSpan보다 짧으면 가운데를
    // 지켜 늘린다. 비유한이거나 거꾸로면 InvalidArgument이고 바꾸지 않는다.
    Result<void> SetView(const Interval<double>& time, const Interval<double>& value) noexcept;
    // 값 축만 바꾼다. 화면을 옮기는 것이 아니라 곡선마다 다른 배율을 얹는 변환이라 SetView처럼
    // 범위를 자르지 않는다(자르면 그림과 잡는 자리가 어긋난다). 비었거나 뒤집힌 범위는 무시한다.
    void MapValue(const Interval<double>& value) noexcept;
    // 음수·비유한은 0으로 둔다.
    void SetSize(Vec2 pixels) noexcept;
    // 그릴 넓이가 있는지다. 거짓이면 아래 변환을 쓰지 않는다.
    bool IsValid() const noexcept;

    double PixelsPerTime() const noexcept;
    double PixelsPerValue() const noexcept;
    double TimeToPixel(double time) const noexcept;
    double ValueToPixel(double value) const noexcept;
    Vec2 ToPixel(double time, double value) const noexcept;
    double TimeAt(double pixelX) const noexcept;
    double ValueAt(double pixelY) const noexcept;

    // pixels만큼 그림을 끈다(내용이 커서를 따라간다).
    void Pan(Vec2 pixels) noexcept;
    // at 아래의 시간·값을 고정하고 보이는 범위에 배율을 곱한다(1보다 작으면 확대). 비유한이거나 0
    // 이하인 배율은 무시한다.
    void ZoomAround(Vec2 at, double timeFactor, double valueFactor) noexcept;

private:
    Interval<double> time_{0, 1};
    Interval<double> value_{0, 1};
    Vec2 size_{};
};

} // namespace rocks::ui
