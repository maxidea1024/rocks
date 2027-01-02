#pragma once

#include <Core/Math/Rect.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <GraphView/GraphSliceLine.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

class GraphZoomText;

// marquee 점선의 대시 길이다(패널 px — 대시와 틈이 같다, UE Old/DashedBorder.png 근사).
inline constexpr float GraphMarqueeDashLength = 3.0f;
// marquee 점선 두께다(패널 px).
inline constexpr float GraphMarqueeLineThickness = 1.0f;
// marquee 점선 색이다(UE MarqueeSelection 흰색).
inline constexpr LinearColor GraphMarqueeColor{1.0f, 1.0f, 1.0f, 1.0f};
// 자르기 선의 색·대시·두께다(패널 px — 11.4.15절 GD-V128, UE SGraphPanel).
inline constexpr LinearColor GraphSliceColor{1.0f, 0.9f, 0.1f, 1.0f};
inline constexpr float GraphSliceDashLength = 8.0f;
inline constexpr float GraphSliceLineThickness = 2.0f;
// 연결 drag 피드백 상자의 커서에서 떨어진 거리다(패널 px — UE DecoratorAdjust = 커서 크기).
inline constexpr Vec2 GraphConnectFeedbackOffset{16.0f, 16.0f};
// 모서리 글의 글꼴·색·가장자리에서 떨어진 거리다(UE Graph.CornerText — BoldCondensed 48, 거리 10.
// FontStyle의 크기는 UE와 같은 단위다).
inline constexpr ui::FontStyle GraphCornerTextFont{ui::Typeface::BoldCondensed, 48.0f};
inline constexpr LinearColor GraphCornerTextColor{0.8f, 0.8f, 0.8f, 0.2f};
inline constexpr float GraphCornerTextPadding = 10.0f;
// 오른쪽 위의 "READ-ONLY"와 확대 글이 가장자리에서 떨어진 거리다(UE SGraphEditorImpl).
inline constexpr float GraphReadOnlyTextPadding = 20.0f;
inline constexpr float GraphZoomTextPadding = 5.0f;
// 왼쪽 위 알림 상자가 가장자리에서 떨어진 거리다(모서리 글과 같다).
inline constexpr float GraphNoticePadding = 10.0f;

// 캔버스 맨 위 덧층이다(Docs/Design/NodeGraph 11.4절 NG5c GD-V23 — 연결선 층·노드 층 위). marquee
// 사각형을 흰 1 px 점선으로 그린다(채움 없음 — UE MarqueeSelection). 포인터는 받지 않는다(캔버스가
// 받는다). 자르기 선(11.4.15절 GD-V128)은 노란 점선이다. 연결 drag 피드백 상자(NG5d GD-V28 —
// 캔버스가 만든 ui::ToolTip)를 자식으로 쥐고 커서 옆에 놓는다(미리보기 선은 연결선 층).
//
// 수명: 캔버스가 만들고 쥔다. 소유 스레드 전용이다.
class GraphOverlayLayer final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphOverlayLayer, Element)

public:
    explicit GraphOverlayLayer(Allocator& allocator) noexcept;
    ~GraphOverlayLayer() noexcept override;

    // 그릴 marquee 사각형이다(패널 좌표 — 비우면 그리지 않는다).
    void SetMarquee(const Optional<Box2<float>>& panelBox) noexcept;

    const Optional<Box2<float>>& Marquee() const noexcept {
        return marquee_;
    }

    // 그릴 자르기 선이다(패널 좌표 — 비우면 그리지 않는다).
    void SetSlice(const Optional<GraphSliceLine>& panelLine) noexcept;

    // 피드백 상자를 바꾼다(null이면 지운다 — 앞 상자는 자식에서 뗀다). 오류: 자식 더하기
    // 실패(상자는 없는 채다).
    Result<void> SetFeedback(const SharedPtr<ui::Element>& box) noexcept;
    // 피드백 상자의 기준 커서(패널 좌표)다. leftOfCursor면 상자 오른쪽 끝을 커서 왼쪽에 둔다(입력
    // 핀에서 끌 때 — UE DecoratorAdjust x 뒤집기).
    void SetFeedbackAnchor(Vec2 cursor, bool leftOfCursor) noexcept;

    const SharedPtr<ui::Element>& Feedback() const noexcept {
        return feedback_;
    }

    // 오른쪽 아래의 글을 바꾼다(null이면 지운다). 오류: 자식 더하기 실패(글은
    // 없는 채다).
    Result<void> SetCorner(const SharedPtr<ui::TextLabel>& label) noexcept;

    const SharedPtr<ui::TextLabel>& Corner() const noexcept {
        return corner_;
    }

    // 왼쪽 위의 알림 상자를 바꾼다(null이면 지운다). 오류: 자식 더하기 실패(상자는 없는 채다).
    Result<void> SetNotice(const SharedPtr<ui::Element>& box) noexcept;

    const SharedPtr<ui::Element>& Notice() const noexcept {
        return notice_;
    }

    // 오른쪽 위의 읽기 전용 글을 바꾼다(null이면 지운다). 배치 안에서도 부를 수 있다. 오류: 자식
    // 더하기 실패(글은 없는 채다).
    Result<void> SetReadOnlyLabel(const SharedPtr<ui::TextLabel>& label) noexcept;

    const SharedPtr<ui::TextLabel>& ReadOnlyLabel() const noexcept {
        return readOnly_;
    }

    // 오른쪽 위의 확대 글을 바꾼다(null이면 지운다). 배치 안에서도 부를 수 있다. 오류: 자식 더하기
    // 실패(글은 없는 채다).
    Result<void> SetZoomText(const SharedPtr<GraphZoomText>& zoom) noexcept;

    const SharedPtr<GraphZoomText>& ZoomText() const noexcept {
        return zoom_;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    // 피드백 상자를 재고 놓는다(Arrange가 실패하면 상자를 떼고 Warning 하나 — drag는 상자 없이
    // 계속한다).
    Result<void> PlaceFeedback(const ui::Geometry& geometry) noexcept;
    Result<void> PlaceCorner(const ui::Geometry& geometry) noexcept;
    Result<void> PlaceNotice(const ui::Geometry& geometry) noexcept;
    // element를 재고 오른쪽 위에서 padding만큼 떨어진 곳에 놓는다.
    Result<void> PlaceTopRight(ui::Element& element, const ui::Geometry& geometry,
                               float padding) noexcept;

    Optional<Box2<float>> marquee_;
    Optional<GraphSliceLine> slice_;
    SharedPtr<ui::Element> feedback_;
    SharedPtr<ui::TextLabel> corner_;
    SharedPtr<ui::Element> notice_;
    SharedPtr<ui::TextLabel> readOnly_;
    SharedPtr<GraphZoomText> zoom_;
    Vec2 feedbackCursor_{};
    bool feedbackLeft_ = false;
};

} // namespace rocks::editor
