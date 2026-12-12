#pragma once

#include <Core/Math/Rect.h>
#include <Core/Optional.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// marquee 점선의 대시 길이다(패널 px — 대시와 틈이 같다, UE Old/DashedBorder.png 근사).
inline constexpr float GraphMarqueeDashLength = 3.0f;
// marquee 점선 두께다(패널 px).
inline constexpr float GraphMarqueeLineThickness = 1.0f;
// marquee 점선 색이다(UE MarqueeSelection 흰색).
inline constexpr LinearColor GraphMarqueeColor{1.0f, 1.0f, 1.0f, 1.0f};

// 캔버스 맨 위 덧층이다(Docs/Design/NodeGraph 11.4절 NG5c GD-V23 — 연결선 층·노드 층 위). marquee
// 사각형을 흰 1 px 점선으로 그린다(채움 없음 — UE MarqueeSelection). 포인터는 받지 않는다(캔버스가
// 받는다). NG5d의 연결 미리보기 선도 이 층에 둔다.
//
// 수명: 캔버스가 만들고 쥔다. 소유 스레드 전용이다.
class GraphOverlayLayer final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphOverlayLayer, Element)

public:
    explicit GraphOverlayLayer(Allocator& allocator) noexcept;

    // 그릴 marquee 사각형이다(패널 좌표 — 비우면 그리지 않는다).
    void SetMarquee(const Optional<Box2<float>>& panelBox) noexcept;

    const Optional<Box2<float>>& Marquee() const noexcept {
        return marquee_;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Optional<Box2<float>> marquee_;
};

} // namespace rocks::editor
