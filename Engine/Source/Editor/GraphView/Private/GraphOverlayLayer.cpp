#include "GraphOverlayLayer.h"

#include "GraphViewLog.h"
#include "GraphZoomText.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

GraphOverlayLayer::GraphOverlayLayer(Allocator& allocator) noexcept : Element(allocator) {
    // 포인터는 캔버스가 받는다.
    SetVisibility(ui::Visibility::HitTestInvisible);
}

GraphOverlayLayer::~GraphOverlayLayer() noexcept = default;

void GraphOverlayLayer::SetMarquee(const Optional<Box2<float>>& panelBox) noexcept {
    if (panelBox == marquee_) {
        return;
    }

    marquee_ = panelBox;
    InvalidatePaint();
}

void GraphOverlayLayer::SetSlice(const Optional<GraphSliceLine>& panelLine) noexcept {
    if (panelLine == slice_) {
        return;
    }

    slice_ = panelLine;
    InvalidatePaint();
}

Result<void> GraphOverlayLayer::SetFeedback(const SharedPtr<ui::Element>& box) noexcept {
    if (box.Get() == feedback_.Get()) {
        return Result<void>::Success();
    }

    if (feedback_.Get() != nullptr) {
        (void)RemoveChild(*feedback_);
        feedback_.Reset();
    }

    InvalidateLayout();
    InvalidatePaint();
    if (box.Get() == nullptr) {
        return Result<void>::Success();
    }

    if (auto added = TryAddChild(box); !added) {
        return added;
    }

    feedback_ = box;
    return Result<void>::Success();
}

Result<void> GraphOverlayLayer::SetCorner(const SharedPtr<ui::TextLabel>& label) noexcept {
    if (corner_) {
        (void)RemoveChild(*corner_);
        corner_.Reset();
    }

    InvalidateLayout();
    InvalidatePaint();
    if (!label) {
        return Result<void>::Success();
    }

    if (auto added = TryAddChild(label); !added) {
        return added;
    }

    corner_ = label;
    return Result<void>::Success();
}

Result<void> GraphOverlayLayer::SetNotice(const SharedPtr<ui::Element>& box) noexcept {
    if (notice_) {
        (void)RemoveChild(*notice_);
        notice_.Reset();
    }

    InvalidateLayout();
    InvalidatePaint();
    if (!box) {
        return Result<void>::Success();
    }

    if (auto added = TryAddChild(box); !added) {
        return added;
    }

    notice_ = box;
    return Result<void>::Success();
}

Result<void> GraphOverlayLayer::SetReadOnlyLabel(const SharedPtr<ui::TextLabel>& label) noexcept {
    if (readOnly_) {
        (void)RemoveChild(*readOnly_);
        readOnly_.Reset();
    }

    InvalidateLayout();
    InvalidatePaint();
    if (!label) {
        return Result<void>::Success();
    }

    if (auto added = TryAddChild(label); !added) {
        return added;
    }

    readOnly_ = label;
    return Result<void>::Success();
}

Result<void> GraphOverlayLayer::SetZoomText(const SharedPtr<GraphZoomText>& zoom) noexcept {
    if (zoom_) {
        (void)RemoveChild(*zoom_);
        zoom_.Reset();
    }

    InvalidateLayout();
    InvalidatePaint();
    if (!zoom) {
        return Result<void>::Success();
    }

    if (auto added = TryAddChild(zoom); !added) {
        return added;
    }

    zoom_ = zoom;
    return Result<void>::Success();
}

void GraphOverlayLayer::SetFeedbackAnchor(Vec2 cursor, bool leftOfCursor) noexcept {
    if (cursor == feedbackCursor_ && leftOfCursor == feedbackLeft_) {
        return;
    }

    feedbackCursor_ = cursor;
    feedbackLeft_ = leftOfCursor;
    InvalidateArrangement();
    InvalidatePaint();
}

Vec2 GraphOverlayLayer::ComputeDesiredSize(float) const noexcept {
    // 캔버스가 자기 크기로 놓는다.
    return {};
}

Result<void> GraphOverlayLayer::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (corner_) {
        if (auto placed = PlaceCorner(geometry); !placed) {
            return placed;
        }
    }

    if (notice_) {
        if (auto placed = PlaceNotice(geometry); !placed) {
            return placed;
        }
    }

    if (readOnly_) {
        if (auto placed = PlaceTopRight(*readOnly_, geometry, GraphReadOnlyTextPadding); !placed) {
            return placed;
        }
    }

    if (zoom_) {
        if (auto placed = PlaceTopRight(*zoom_, geometry, GraphZoomTextPadding); !placed) {
            return placed;
        }
    }

    if (feedback_.Get() == nullptr) {
        return Result<void>::Success();
    }

    // 피드백 상자는 보조 표시다 — 놓지 못해도 캔버스 배치를 실패시키지 않는다.
    if (auto placed = PlaceFeedback(geometry); !placed) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not place its connection feedback ({Error}); the drag "
                     "continues without it",
                     ErrorCodeName(placed.Error()));
        (void)RemoveChild(*feedback_);
        feedback_.Reset();
        InvalidatePaint();
    }

    return Result<void>::Success();
}

Result<void> GraphOverlayLayer::PlaceCorner(const ui::Geometry& geometry) noexcept {
    const Vec2 size = corner_->GetDesiredSize();
    const Vec2 origin{geometry.size.x - GraphCornerTextPadding - size.x,
                      geometry.size.y - GraphCornerTextPadding - size.y};
    return corner_->Arrange(
        geometry.MakeChild(size, ui::AffineTransform2D{1, 0, 0, 1, origin.x, origin.y}, {}, {}));
}

Result<void> GraphOverlayLayer::PlaceNotice(const ui::Geometry& geometry) noexcept {
    return notice_->Arrange(geometry.MakeChild(
        notice_->GetDesiredSize(),
        ui::AffineTransform2D{1, 0, 0, 1, GraphNoticePadding, GraphNoticePadding}, {}, {}));
}

Result<void> GraphOverlayLayer::PlaceTopRight(ui::Element& element, const ui::Geometry& geometry,
                                              float padding) noexcept {
    // 캔버스가 배치하다가 글을 바꾸므로 여기서 잰다(글 하나라 싸다).
    const float scale = MeasuredLayoutScale();
    if (auto measured = element.Prepass(scale > 0.0f ? scale : 1.0f); !measured) {
        return measured;
    }

    const Vec2 size = element.GetDesiredSize();
    return element.Arrange(geometry.MakeChild(
        size, ui::AffineTransform2D{1, 0, 0, 1, geometry.size.x - padding - size.x, padding}, {},
        {}));
}

Result<void> GraphOverlayLayer::PlaceFeedback(const ui::Geometry& geometry) noexcept {
    // 커서 오른쪽 아래(입력 핀에서 끌면 왼쪽 아래)다. 패널 밖으로 나가도 자르지 않는다(UE와 같다
    // — 커서를 따라간다).
    // 상자는 포인터 사건·배치 안에서 바뀔 수 있어 여기서 잰다(작은 상자 — 프레임마다 재도 싸다).
    const float scale = MeasuredLayoutScale();
    if (auto measured = feedback_->Prepass(scale > 0.0f ? scale : 1.0f); !measured) {
        return measured;
    }

    const Vec2 size = feedback_->GetDesiredSize();
    const Vec2 origin{feedbackLeft_ ? feedbackCursor_.x - GraphConnectFeedbackOffset.x - size.x
                                    : feedbackCursor_.x + GraphConnectFeedbackOffset.x,
                      feedbackCursor_.y + GraphConnectFeedbackOffset.y};
    return feedback_->Arrange(
        geometry.MakeChild(size, ui::AffineTransform2D{1, 0, 0, 1, origin.x, origin.y}, {}, {}));
}

Result<void> GraphOverlayLayer::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (slice_) {
        const Vec2 ends[] = {slice_->start, slice_->end};
        ui::LineStyle cut;
        cut.color = GraphSliceColor;
        cut.thickness = GraphSliceLineThickness;
        cut.dashLength = GraphSliceDashLength;
        if (auto painted = list.TryAddLines(GetGeometry(), ends, cut, layer); !painted) {
            return painted;
        }
    }

    if (!marquee_) {
        return Result<void>::Success();
    }

    // 닫힌 사각형이다(마지막 점이 첫 점 — 점선이 모서리에서 이어진다).
    const Box2<float>& box = *marquee_;
    const Vec2 points[] = {{box.min.x, box.min.y},
                           {box.max.x, box.min.y},
                           {box.max.x, box.max.y},
                           {box.min.x, box.max.y},
                           {box.min.x, box.min.y}};
    ui::LineStyle style;
    style.color = GraphMarqueeColor;
    style.thickness = GraphMarqueeLineThickness;
    style.antialias = false;
    style.dashLength = GraphMarqueeDashLength;
    return list.TryAddLines(GetGeometry(), points, style, layer);
}

} // namespace rocks::editor
