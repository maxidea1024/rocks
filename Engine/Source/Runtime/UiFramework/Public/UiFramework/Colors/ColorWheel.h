#pragma once

#include <UiFramework/Colors/ColorArea.h>

namespace rocks::ui {

// 색상환 원하는 크기다(UE 그림 192 + 선택자 8).
inline constexpr Vec2 ColorWheelSize{200.0f, 200.0f};

// 색상환이다(Docs/Design/UiToolkit 25.4절 — UE SColorWheel). 각 = 색상(0°가 +X, 화면에서 시계
// 방향), 반지름 = 채도이고 명도·알파는 바꾸지 않는다. 원 밖 누름은 처리하지 않는다. 그림은 생성
// 이미지 ColorPicker/ColorWheel(25.2절 — 앱이 RegisterGeneratedUiImages로 등록)을 위젯 전체에
// 그린다. 키: 왼쪽·오른쪽 = 색상 ∓·±1°, 위·아래 = 채도 ±·∓0.01.
//
// 사용 예:
//   auto wheel = SharedPtr<ColorWheel>::TryMake(allocator, allocator);
//   (void)wheel.Value()->SetSelectedColor(color.LinearRGBToHSV());
//   wheel.Value()->SetOnValueChanged(Delegate<void(LinearColor)>::CreateLambda(
//       [](LinearColor hsv) noexcept { Apply(hsv); }));
class ROCKS_UIFRAMEWORK_API ColorWheel final : public ColorArea {
    ROCKS_UI_ELEMENT(ColorWheel, ColorArea)

public:
    explicit ColorWheel(Allocator& allocator) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;

protected:
    Optional<uint32> RegionAt(Vec2 local) const noexcept override;
    LinearColor ColorAt(uint32 region, Vec2 point) const noexcept override;
    Vec2 ClampToRegion(uint32 region, Vec2 point) const noexcept override;
    Optional<Vec2> SelectorPoint(uint32 region) const noexcept override;
    float DragScale(uint32 region) const noexcept override;
    Optional<LinearColor> StepByKey(input::Key key, float scale) const noexcept override;
    Result<void> PaintArea(PaintList& list, int32 layer) const noexcept override;

private:
    Vec2 Center() const noexcept;
    float Radius() const noexcept;
};

} // namespace rocks::ui
