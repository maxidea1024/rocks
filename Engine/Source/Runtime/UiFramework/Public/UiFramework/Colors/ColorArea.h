#pragma once

#include <Core/Delegate.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ColorPickerStyle.h>

namespace rocks::ui {

// 색 영역 끌기·키 단계 값이다(Docs/Design/UiToolkit 25.4·25.11절 — UE SColorWheel 0.35·
// SColorSpectrum 0.4·CtrlMultiplier 0.1).
inline constexpr float WheelDragScale = 0.35f;
inline constexpr float SpectrumDragScale = 0.4f;
inline constexpr float PickerCtrlScale = 0.1f;
// 키 한 단계(색상 1°·채도 등 0.01)와 Shift 배수다.
inline constexpr float ColorAreaHueStep = 1.0f;
inline constexpr float ColorAreaUnitStep = 0.01f;
inline constexpr float ColorAreaShiftScale = 10.0f;
// 색상 막대 끝 값이다(360은 0으로 감겨 위로 튀지 않게 — UE Hue 막대 359.999).
inline constexpr float HueSliderEnd = 359.999f;

// 색 영역(색상환·스펙트럼·사각형)의 공통 동작이다(25.4절 — UE SColorWheel·SColorSpectrum의 같은
// 부분). 누르면 그 자리 색, 끌면 커서를 잠그고 상대 이동 × 배율(Ctrl × 0.1)로 선택 점을 옮기며,
// 놓으면 커서를 선택자 자리에 둔다. 초점을 받고 방향키(Shift × 10, Ctrl × 0.1)로 바꾼다. 선택 색은
// HSV(R = H 도, G = S, B = V, A)다. 파생 부품은 영역 판정·점 ↔ 색·그리기를 정한다.
class ROCKS_UIFRAMEWORK_API ColorArea : public Element {
    ROCKS_UI_ELEMENT(ColorArea, Element)

public:
    // 선택 색(HSV)이다. 유한하지 않으면 InvalidArgument다(알리지 않는다).
    Result<void> SetSelectedColor(LinearColor hsv) noexcept;
    LinearColor SelectedColor() const noexcept;
    // 선택자를 보일지다(스포이드 중 숨김 — 25.8절).
    void SetShowSelector(bool show) noexcept;
    // 스타일(부르지 않으면 활성 앱의 "ColorPicker")이다.
    void SetColorPickerStyle(const ColorPickerStyle& style) noexcept;

    // 사건: 값 바뀜(HSV), 끌기 시작·끝(UE OnMouseCaptureBegin·End).
    void SetOnValueChanged(Delegate<void(LinearColor)>&& callback) noexcept;
    void SetOnDragBegin(Delegate<void()>&& callback) noexcept;
    void SetOnDragEnd(Delegate<void()>&& callback) noexcept;
    bool IsDragging() const noexcept;

    bool SupportsKeyboardFocus() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    explicit ColorArea(Allocator& allocator) noexcept;

    // 로컬 점이 누를 수 있는 곳이면 그 구역 번호(0부터)다. 아니면 비어 있다.
    virtual Optional<uint32> RegionAt(Vec2 local) const noexcept = 0;
    // 구역 안 점의 색이다(바꾸지 않는 성분은 지금 선택 색에서).
    virtual LinearColor ColorAt(uint32 region, Vec2 point) const noexcept = 0;
    // 점을 구역 안으로 자른다.
    virtual Vec2 ClampToRegion(uint32 region, Vec2 point) const noexcept = 0;
    // 구역의 선택자 점이다(그 구역에 그릴 수 없으면 비어 있다).
    virtual Optional<Vec2> SelectorPoint(uint32 region) const noexcept = 0;
    // 상대 끌기 배율이다.
    virtual float DragScale(uint32 region) const noexcept = 0;
    // 방향키(PageUp·PageDown 포함) 한 단계의 새 색이다. 다루지 않는 키면 비어 있다.
    virtual Optional<LinearColor> StepByKey(input::Key key, float scale) const noexcept = 0;
    // 영역 그림(선택자 아래)이다.
    virtual Result<void> PaintArea(PaintList& list, int32 layer) const noexcept = 0;
    // 선택자를 그릴 구역 수다.
    virtual uint32 RegionCount() const noexcept;

    const ColorPickerStyle& Style() const noexcept;
    // 값을 바꾸고 알린다(같으면 알리지 않는다).
    void ChangeSelected(LinearColor hsv) noexcept;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    void EndDrag() noexcept;

    LinearColor selected_{0, 0, 1, 1};
    bool showSelector_ = true;
    ColorPickerStyle style_;
    bool styleExplicit_ = false;
    bool dragging_ = false;
    uint32 dragRegion_ = 0;
    Vec2 dragPoint_{};
    PointerSource source_ = PointerSource::Mouse;
    uint32 user_ = 0;
    uint32 pointer_ = 0;
    Delegate<void(LinearColor)> changed_;
    Delegate<void()> beginDrag_;
    Delegate<void()> endDrag_;
};

} // namespace rocks::ui
