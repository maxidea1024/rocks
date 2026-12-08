#pragma once

#include <Core/Optional.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ChartStyle.h>

namespace rocks::ui {

class TextLabel;

// 차트 판독 오버레이다(Docs/Design/UiToolkit 30.4절 — XYChart만 쓴다). 차트 전체를 덮는 맞힘 없는
// 자식이고, 세로 커서 선(Primary)과 판독 판(툴팁 바탕 + 글자)을 그린다. hover가 바뀌면 이것만 다시
// 그려 차트 시리즈 기록은 그대로다. 판독 글자 레이블은 트리에 넣지 않고 직접 배치·그린다(글자가
// 바뀌어 원하는 크기가 달라져도 창 그리기 계획을 다시 만들지 않게).
class ROCKS_TOOLELEMENTS_API ChartOverlay final : public Element {
    ROCKS_UI_ELEMENT(ChartOverlay, Element)

public:
    explicit ChartOverlay(Allocator& allocator) noexcept;

    // 판독 글자 레이블(트리 밖)이다. 차트가 shaping한다.
    Result<void> Initialize(SharedPtr<TextLabel> label) noexcept;
    TextLabel* Label() const noexcept;
    // 그림 영역(차트 로컬)과 커서 x(그림 영역 로컬 — 비우면 숨김)다.
    void Show(Box2<float> plot, Optional<float> cursor) noexcept;
    Optional<float> Cursor() const noexcept;
    // 판독 판 자리(차트 로컬 — 시험)다. 판 안 여백·커서와 사이는 활성 "Chart" 항목이다(42.7절
    // UWS4c).
    Box2<float> PanelBounds() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;

    SharedPtr<TextLabel> label_;
    Vec4 readoutPadding_ = ChartStyle{}.readoutPadding;
    float readoutGap_ = ChartStyle{}.readoutGap;
    Box2<float> plot_{};
    Optional<float> cursor_{};
};

} // namespace rocks::ui
