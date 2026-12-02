#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ColorPickerStyle.h>
#include <UiFramework/Application/Platform.h>
#include <ToolElements/Colors/ColorSliderOrientation.h>

namespace rocks::ui {

class SpinBox;
class TextShaper;

// 색 막대 배치 값이다(UE SColorSlider — 가로 [레이블 8] + 8 + [막대 123] + 8 + [숫자 칸 60] =
// 207×20, 세로 28×200, 선택자 두께 3, 막대 반경 4).
inline constexpr Vec2 ColorSliderHorizontalSize{207.0f, 20.0f};
inline constexpr Vec2 ColorSliderVerticalSize{28.0f, 200.0f};
inline constexpr float ColorSliderLabelWidth = 8.0f;
inline constexpr float ColorSliderGap = 8.0f;
inline constexpr float ColorSliderSpinWidth = 60.0f;
inline constexpr float ColorSliderSelectorThickness = 3.0f;
inline constexpr float ColorSliderBarRadius = 4.0f;
// 가로 선택자 3×18(y 1)·세로 선택자 26×3(x 1)의 긴 변 여백이다.
inline constexpr float ColorSliderSelectorInset = 1.0f;
// 숫자 칸 소수 자리(UE MaxFractionalDigits 3)다.
inline constexpr int32 ColorSliderMinFractionalDigits = 1;
inline constexpr int32 ColorSliderMaxFractionalDigits = 3;

// 색 막대다(Docs/Design/UiToolkit 25.5절 — UE SColorSlider). 그라데이션 막대를 누르고 끌면 절대
// 위치로 값을 정하고(단계에 맞춤), 가로면 옆 숫자 칸(SpinBox)으로도 바꾼다. 값이 막대 최대를 넘으면
// 막대 최대를 넓힌다(동적 최대, 기본 켬 — HDR). 화면을 구성하기 전에 Initialize를 부른다.
//
// 사용 예:
//   auto red = SharedPtr<ColorSlider>::TryMake(allocator, allocator, shaper, platform);
//   (void)red.Value()->Initialize(SmallFontSize, ColorSliderOrientation::Horizontal);
//   const LinearColor ends[] = {LinearColor::Black(), {1, 0, 0, 1}};
//   (void)red.Value()->SetGradient(ends);
//   red.Value()->SetOnValueChanged(Delegate<void(double)>::CreateLambda(
//       [](double value) noexcept { ApplyRed(value); }));
class ROCKS_TOOLELEMENTS_API ColorSlider final : public Element {
    ROCKS_UI_ELEMENT(ColorSlider, Element)

public:
    ColorSlider(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~ColorSlider() noexcept override;

    // 방향을 정하고 가로면 숫자 칸을 만든다. 한 번만 부른다(두 번째는 AlreadyExists).
    Result<void> Initialize(float fontSize, ColorSliderOrientation orientation) noexcept;
    // 가로 막대 왼쪽 레이블이다(UE Label — 글자 Element를 호출자가 만든다). 빈 포인터면 뗀다.
    Result<void> SetLabel(const SharedPtr<Element>& label) noexcept;

    // 값이다(숫자 범위로 자른다, 알리지 않는다). 유한하지 않으면 InvalidArgument다.
    Result<void> SetValue(double value) noexcept;
    double Value() const noexcept;
    // 막대 범위(기본 0..1)·숫자 범위(기본 0..큰 값)다. 최소 >= 최대·비유한이면 InvalidArgument다.
    Result<void> SetSliderRange(double minimum, double maximum) noexcept;
    Result<void> SetSpinRange(double minimum, double maximum) noexcept;
    double SliderMaximum() const noexcept;
    // 단계(기본 0.01)다. 음수·비유한이면 InvalidArgument다.
    Result<void> SetDelta(double delta) noexcept;
    // 동적 최대(기본 켬 — 값이 막대 최대를 넘으면 막대 최대를 값으로)다.
    void SetDynamicMaximum(bool enabled) noexcept;
    // 그라데이션 색들(시작 → 끝, 세로면 시작이 아래)이다. 둘보다 적거나 비유한이면
    // InvalidArgument다.
    Result<void> SetGradient(Span<const LinearColor> colors) noexcept;
    void SetAlphaBackground(bool enabled) noexcept;
    void SetUseSrgb(bool useSrgb) noexcept;
    // 스타일(UE ColorPicker.* — 부르지 않으면 활성 앱의 "ColorPicker")이다.
    void SetColorPickerStyle(const ColorPickerStyle& style) noexcept;

    // 사건: 값 바뀜(막대 끌기·숫자 칸), 막대 끌기 시작·끝, 숫자 칸 끌기 시작·끝(UE OnBegin/End
    // SliderMovement·SpinBoxMovement).
    void SetOnValueChanged(Delegate<void(double)>&& callback) noexcept;
    void SetOnBarDragBegin(Delegate<void()>&& callback) noexcept;
    void SetOnBarDragEnd(Delegate<void(double)>&& callback) noexcept;
    void SetOnSpinDragBegin(Delegate<void()>&& callback) noexcept;
    void SetOnSpinDragEnd(Delegate<void(double)>&& callback) noexcept;

    // 숫자 칸(가로만)이다. 끄는 중인지와 막대 사각형(로컬)이다(시험·선택기).
    SpinBox* Spin() const noexcept;
    bool IsDragging() const noexcept;
    Box2<float> BarBounds() const noexcept;
    // 선택자 사각형(로컬)이다.
    Box2<float> SelectorBounds() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 막대 위 로컬 점의 값이다(선택자 위치 식의 역 — 단계에 맞춤).
    double ValueAt(Vec2 local) const noexcept;
    // 값을 바꾸고 숫자 칸·동적 최대를 맞춘 뒤 알린다.
    void ApplyValue(double value, bool notify) noexcept;
    void GrowSliderMaximum(double value) noexcept;
    float Fraction() const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    SharedPtr<SpinBox> spin_;
    SharedPtr<Element> label_;
    ColorSliderOrientation orientation_ = ColorSliderOrientation::Horizontal;
    bool initialized_ = false;
    ColorPickerStyle style_;
    bool styleExplicit_ = false;
    Array<LinearColor> gradient_;
    double value_ = 0;
    double sliderMin_ = 0;
    double sliderMax_ = 1;
    double spinMin_ = 0;
    double spinMax_;
    double delta_;
    bool dynamicMaximum_ = true;
    bool alphaBackground_ = false;
    bool useSrgb_ = true;
    bool dragging_ = false;
    bool hovered_ = false;
    PointerSource source_ = PointerSource::Mouse;
    uint32 user_ = 0;
    uint32 pointer_ = 0;
    Delegate<void(double)> changed_;
    Delegate<void()> barBegin_;
    Delegate<void(double)> barEnd_;
    Delegate<void()> spinBegin_;
    Delegate<void(double)> spinEnd_;
};

} // namespace rocks::ui
