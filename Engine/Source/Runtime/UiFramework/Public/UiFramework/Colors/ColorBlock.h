#pragma once

#include <Core/Delegate.h>
#include <UiCore/Element.h>
#include <UiFramework/Colors/ColorBlockAlphaMode.h>

namespace rocks::ui {

// 색 견본 기본 크기다(UE SColorBlock Size 16×16).
inline constexpr Vec2 ColorBlockDefaultSize{16.0f, 16.0f};

// 색 견본이다(Docs/Design/UiToolkit 25.3절 — UE SColorBlock). 색 하나를 칸에 채운다. 알파 배경(체크
// 무늬)·알파 표시 모드·HDR 넘침(스톱 셋)·sRGB 표시를 고를 수 있다. 원하는 크기는 SetSize다.
//
// 사용 예:
//   auto swatch = SharedPtr<ColorBlock>::TryMake(allocator, allocator);
//   (void)swatch.Value()->SetColor({1, 0, 0, 0.5f});
//   swatch.Value()->SetShowAlphaBackground(true);
//   swatch.Value()->SetAlphaMode(ColorBlockAlphaMode::SeparateReverse);
class ROCKS_UIFRAMEWORK_API ColorBlock final : public Element {
    ROCKS_UI_ELEMENT(ColorBlock, Element)

public:
    explicit ColorBlock(Allocator& allocator) noexcept;

    // 색이다(HSV로 받기면 R = H 도, G = S, B = V). 유한하지 않으면 InvalidArgument다.
    Result<void> SetColor(LinearColor color) noexcept;
    LinearColor GetColor() const noexcept;
    void SetColorIsHsv(bool hsv) noexcept;
    void SetShowAlphaBackground(bool show) noexcept;
    // sRGB 표시(기본 켬 — 25.3절)다.
    void SetUseSrgb(bool useSrgb) noexcept;
    void SetAlphaMode(ColorBlockAlphaMode mode) noexcept;
    // 네 모서리 반경(왼쪽 위부터 시계 방향)이다. 음수·비유한이면 InvalidArgument다.
    Result<void> SetCornerRadius(Vec4 radius) noexcept;
    Vec4 GetCornerRadius() const noexcept;
    // 원하는 크기다. 음수·비유한이면 InvalidArgument다.
    Result<void> SetSize(Vec2 size) noexcept;
    // 누름 콜백이다(UE OnMouseButtonDown — 묶였을 때만 누름을 처리한다).
    void SetOnPressed(Delegate<void(const PointerEvent&)>&& callback) noexcept;

    // 보이는 선형 색이다(HSV면 RGB로 — 시험·갤러리).
    LinearColor DisplayedColor() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;

private:
    // 긴 축의 from..to 구간에 색 하나(HDR이면 스톱 셋)를 그린다.
    Result<void> PaintSection(PaintList& list, int32 layer, float from, float to, LinearColor rgb,
                              bool ignoreAlpha) const noexcept;

    LinearColor color_{1, 1, 1, 1};
    bool hsv_ = false;
    bool showAlphaBackground_ = false;
    bool useSrgb_ = true;
    ColorBlockAlphaMode alphaMode_ = ColorBlockAlphaMode::Combined;
    Vec4 cornerRadius_{};
    Vec2 size_ = ColorBlockDefaultSize;
    Delegate<void(const PointerEvent&)> pressed_;
};

} // namespace rocks::ui
