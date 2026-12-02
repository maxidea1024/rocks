#pragma once

#include <Core/Optional.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// flame chart 고름 오버레이다(Docs/Design/UiToolkit 30.4절 — FlameChart만 쓴다). 차트 전체를 덮는
// 맞힘 없는 자식이고, 고른 시간 범위 띠(Primary × 0.2)와 고른 구간 외곽선(Primary 2 px)을 그림 영역
// 안에 그린다. 고름·범위 끌기가 바뀌면 이것만 다시 그려 구간 상자·글자 기록은 그대로다.
class ROCKS_TOOLELEMENTS_API FlameHighlight final : public Element {
    ROCKS_UI_ELEMENT(FlameHighlight, Element)

public:
    explicit FlameHighlight(Allocator& allocator) noexcept;

    // plot은 그림 영역(차트 로컬 — 자르기), band는 범위 띠의 x 시작·끝(차트 로컬 — 비우면 없음),
    // outline은 고른 구간 상자(차트 로컬 — 비우면 없음)다. 바뀌었을 때만 다시 그린다.
    void Show(Box2<float> plot, Optional<Vec2> band, Optional<Box2<float>> outline) noexcept;
    Optional<Vec2> Band() const noexcept;
    Optional<Box2<float>> Outline() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    Box2<float> plot_{};
    Optional<Vec2> band_{};
    Optional<Box2<float>> outline_{};
};

} // namespace rocks::ui
