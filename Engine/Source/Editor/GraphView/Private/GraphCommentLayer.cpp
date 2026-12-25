#include "GraphCommentLayer.h"

#include "GraphCommentRules.h"
#include "GraphLayerElements.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

GraphCommentLayer::GraphCommentLayer(Allocator& allocator,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator),
      shaper_(static_cast<SharedPtr<ui::TextShaper>&&>(shaper)), order_(allocator),
      visible_(allocator), nextVisible_(allocator) {
    // 포인터는 캔버스가 받는다.
    SetVisibility(ui::Visibility::HitTestInvisible);
}

Result<void> GraphCommentLayer::Sync(Span<const nodegraph::CommentBox> comments,
                                     const GraphNodeStyle& style) noexcept {
    // 문서와 자식 모두 id 순이라 나란히 걸어가며 맞춘다(없어진 것은 떼고, 새 것은 그 자리에
    // 넣는다). 주석 하나가 실패해도 나머지는 맞추고 첫 오류를 돌려준다.
    Result<void> synced = Result<void>::Success();
    const auto keep = [&synced](ErrorCode error) noexcept {
        if (synced) {
            synced = Result<void>::Failure(error);
        }
    };
    usize at = 0;
    for (const nodegraph::CommentBox& comment : comments) {
        usize found = at;
        while (found < ChildCount() && !(CommentAt(found)->CommentId() == comment.id)) {
            ++found;
        }

        if (found < ChildCount()) {
            for (; found > at; --found) {
                (void)RemoveChild(*ChildAt(at));
            }
        } else {
            auto made = SharedPtr<GraphCommentElement>::TryMake(allocator_, allocator_, shaper_);
            if (!made) {
                keep(made.Error());
                continue;
            }

            if (auto inserted = TryInsertChild(at, SharedPtr<ui::Element>(made.Value()));
                !inserted) {
                keep(inserted.Error());
                continue;
            }
        }

        if (auto filled = CommentAt(at)->SetContent(comment, style); !filled) {
            keep(filled.Error());
        }

        ++at;
    }

    while (ChildCount() > at) {
        if (!RemoveChild(*ChildAt(ChildCount() - 1))) {
            break;
        }
    }

    visible_.Clear();
    InvalidatePaintPlan();
    InvalidateArrangement();
    if (auto sorted = SortForPaint(); !sorted) {
        keep(sorted.Error());
    }

    return synced;
}

void GraphCommentLayer::ClearComments() noexcept {
    order_.Clear();
    visible_.Clear();
    while (ChildCount() > 0) {
        if (!RemoveChild(*ChildAt(ChildCount() - 1))) {
            break;
        }
    }

    InvalidatePaintPlan();
    InvalidateArrangement();
}

Result<void> GraphCommentLayer::SortForPaint() noexcept {
    order_.Clear();
    Array<GraphBoxItem> items(allocator_);
    if (auto reserved = items.TryReserve(ChildCount()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < ChildCount(); ++index) {
        const GraphCommentElement& comment = *CommentAt(index);
        // 예약했으므로 실패하지 않는다.
        (void)items.TryPushBack(GraphBoxItem{.id = comment.CommentId(), .box = comment.Bounds()});
    }

    return SortGraphCommentsForPaint(items.View(), order_);
}

GraphCommentElement* GraphCommentLayer::CommentAt(usize index) const noexcept {
    Element* child = ChildAt(index);
    return child != nullptr ? static_cast<GraphCommentElement*>(child) : nullptr;
}

GraphCommentElement* GraphCommentLayer::Find(Guid comment) const noexcept {
    for (usize index = 0; index < ChildCount(); ++index) {
        GraphCommentElement* element = CommentAt(index);
        if (element->CommentId() == comment) {
            return element;
        }
    }

    return nullptr;
}

GraphCommentElement* GraphCommentLayer::CommentInPaintOrder(usize index) const noexcept {
    return index < order_.Size() ? CommentAt(order_[index]) : nullptr;
}

void GraphCommentLayer::SetView(const GraphViewTransform& view) noexcept {
    if (view == view_) {
        return;
    }

    view_ = view;
    InvalidateArrangement();
    InvalidatePaint();
}

Vec2 GraphCommentLayer::ComputeDesiredSize(float) const noexcept {
    // 캔버스가 자기 크기로 놓는다.
    return {};
}

Result<void> GraphCommentLayer::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const float zoom = view_.Zoom();
    nextVisible_.Clear();
    for (const usize index : order_) {
        GraphCommentElement* comment = CommentAt(index);
        if (comment == nullptr) {
            continue;
        }

        comment->SetBubbleView(zoom, view_.Detail() <= GraphDetail::Medium);
        const Box2<float> box = comment->Bounds();
        const Vec2 size = box.Size();
        const Vec2 panel = view_.GraphToPanel(box.min);
        const float margin = comment->OutlineReach() * zoom;
        // 말풍선은 상자 위와 오른쪽으로 나간다(화면 크기 그대로).
        const Vec2 bubble = comment->BubbleSize();
        const float width = math::Max(size.x * zoom, bubble.x);
        const float above = bubble.y > 0.0f ? bubble.y + comment->BubbleLift() : 0.0f;
        if (panel.x + width < -margin || panel.y + size.y * zoom < -margin ||
            panel.x > geometry.size.x + margin || panel.y - above > geometry.size.y + margin) {
            continue;
        }

        if (auto arranged = comment->Arrange(geometry.MakeChild(
                size, ui::AffineTransform2D{zoom, 0, 0, zoom, panel.x, panel.y}, {}, {}));
            !arranged) {
            return arranged;
        }

        if (auto pushed = nextVisible_.TryPushBack(ChildRefAt(index)); !pushed) {
            return pushed;
        }
    }

    if (TakeVisibleElements(visible_, nextVisible_)) {
        InvalidatePaintPlan();
    }

    return Result<void>::Success();
}

Span<const SharedPtr<ui::Element>> GraphCommentLayer::PaintChildren() const noexcept {
    return visible_.View();
}

} // namespace rocks::editor
