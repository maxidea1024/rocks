#include "GraphCaptionLayer.h"

#include "GraphLayerElements.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::editor {

GraphCaptionLayer::GraphCaptionLayer(Allocator& allocator,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), placements_(allocator),
      entries_(allocator), lookup_(allocator), order_(allocator), visible_(allocator),
      nextVisible_(allocator) {
    SetVisibility(ui::Visibility::HitTestInvisible);
}

void GraphCaptionLayer::ClearCaptions() noexcept {
    if (entries_.IsEmpty()) {
        return;
    }

    visible_.Clear();
    order_.Clear();
    lookup_.Clear();
    for (Entry& entry : entries_) {
        (void)RemoveChild(*entry.element);
    }

    entries_.Clear();
    InvalidatePaintPlan();
}

void GraphCaptionLayer::SetNodeStyle(const GraphNodeStyle& style) noexcept {
    style_ = style;
    // 말줄임표도 글꼴 크기를 따른다. 다음 Place가 다시 만든다.
    ellipsis_.Reset();
    ClearCaptions();
}

void GraphCaptionLayer::SetView(const GraphViewTransform& view) noexcept {
    view_ = view;
}

Result<void> GraphCaptionLayer::MakeEllipsis() noexcept {
    if (ellipsis_) {
        return Result<void>::Success();
    }

    auto made = ui::MakeEllipsisMarker(allocator_, shaper_, style_.bubbleFont.size);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ellipsis_ = made.Value();
    return Result<void>::Success();
}

Result<usize> GraphCaptionLayer::Acquire(Guid node, usize& nextFree) noexcept {
    while (nextFree < entries_.Size() && entries_[nextFree].isUsed) {
        ++nextFree;
    }

    if (nextFree == entries_.Size()) {
        Entry made;
        auto element = SharedPtr<GraphCaptionElement>::TryMake(allocator_, allocator_);
        if (!element) {
            return Result<usize>::Failure(element.Error());
        }

        made.element = element.Value();
        if (auto ready = made.element->Initialize(ellipsis_); !ready) {
            return Result<usize>::Failure(ready.Error());
        }

        if (auto added = TryAddChild(made.element); !added) {
            return Result<usize>::Failure(added.Error());
        }

        const SharedPtr<GraphCaptionElement> kept = made.element;
        if (auto pushed = entries_.TryPushBack(Move(made)); !pushed) {
            (void)RemoveChild(*kept);
            return Result<usize>::Failure(pushed.Error());
        }
    }

    Entry& entry = entries_[nextFree];
    if (const usize* owner = lookup_.Find(entry.node); owner != nullptr && *owner == nextFree) {
        (void)lookup_.Erase(entry.node);
    }

    entry.node = Guid{};
    entry.caption = 0;
    entry.isReady = false;
    if (auto inserted = lookup_.Insert(Guid(node), usize(nextFree)); !inserted) {
        return Result<usize>::Failure(inserted.Error());
    }

    entry.node = node;
    return Result<usize>::Success(nextFree);
}

void GraphCaptionLayer::BindCaption(Entry& entry, uint32 caption,
                                    const GraphNodeActivitySource& source) noexcept {
    entry.caption = caption;
    entry.isReady = false;
    auto text = source.Caption(entry.node, caption);
    if (text && text.Value().IsEmpty()) {
        return;
    }

    const Result<void> bound = text ? entry.element->SetCaption(shaper_, text.Value(), style_)
                                    : Result<void>::Failure(text.Error());
    if (!bound) {
        Log::Warning(LogGraphView,
                     "The running state of graph node {Node} could not be written above it "
                     "({Error})",
                     entry.node, ErrorCodeName(bound.Error()));
        return;
    }

    entry.isReady = true;
}

Result<void> GraphCaptionLayer::Place(const GraphNodeActivitySource& source,
                                      float layoutScale) noexcept {
    order_.Clear();
    for (Entry& entry : entries_) {
        entry.isUsed = false;
    }

    if (placements_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto made = MakeEllipsis(); !made) {
        return made;
    }

    // 이미 글이 있는 노드가 먼저 자기 것을 지킨다.
    for (const GraphCaptionPlacement& placement : placements_) {
        if (const usize* found = lookup_.Find(placement.node)) {
            entries_[*found].isUsed = true;
        }
    }

    usize nextFree = 0;
    for (const GraphCaptionPlacement& placement : placements_) {
        const usize* found = lookup_.Find(placement.node);
        const Result<usize> at =
            found != nullptr ? Result<usize>::Success(*found) : Acquire(placement.node, nextFree);
        if (!at) {
            return Result<void>::Failure(at.Error());
        }

        Entry& entry = entries_[at.Value()];
        entry.isUsed = true;
        entry.anchor = placement.anchor;
        if (entry.caption != placement.caption) {
            BindCaption(entry, placement.caption, source);
        }

        if (!entry.isReady) {
            continue;
        }

        entry.element->SetLevel(placement.level);
        (void)entry.element->SetRenderOpacity(placement.opacity);
        // 배치 안에서 글이 바뀌므로 여기서 잰다. 그대로면 바로 돌아온다.
        if (auto measured = entry.element->Prepass(layoutScale); !measured) {
            return measured;
        }

        if (auto pushed = order_.TryPushBack(at.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void GraphCaptionLayer::RefreshCaption(Guid node, uint32 caption,
                                       const GraphNodeActivitySource& source) noexcept {
    const usize* found = lookup_.Find(node);
    if (caption == 0 || found == nullptr) {
        return;
    }

    Entry& entry = entries_[*found];
    if (entry.isUsed && entry.caption != caption) {
        BindCaption(entry, caption, source);
    }
}

void GraphCaptionLayer::SetLook(Guid node, float level, float opacity) noexcept {
    const usize* found = lookup_.Find(node);
    if (found != nullptr && entries_[*found].isUsed) {
        entries_[*found].element->SetLevel(level);
        (void)entries_[*found].element->SetRenderOpacity(opacity);
    }
}

const GraphCaptionElement* GraphCaptionLayer::FindShown(Guid node) const noexcept {
    const usize* found = lookup_.Find(node);
    if (found == nullptr) {
        return nullptr;
    }

    for (const SharedPtr<ui::Element>& shown : visible_) {
        if (shown.Get() == entries_[*found].element.Get()) {
            return entries_[*found].element.Get();
        }
    }

    return nullptr;
}

Vec2 GraphCaptionLayer::ComputeDesiredSize(float) const noexcept {
    // 캔버스가 자기 크기로 놓는다.
    return {};
}

Result<void> GraphCaptionLayer::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const float zoom = view_.Zoom();
    const Box2<float> panel({0.0f, 0.0f}, geometry.size);
    nextVisible_.Clear();
    for (const usize index : order_) {
        const Entry& entry = entries_[index];
        const Vec2 size = entry.element->GetDesiredSize();
        const Vec2 corner = view_.GraphToPanel(entry.anchor - Vec2{size.x * 0.5f, size.y});
        if (!Box2<float>(corner, corner + size * zoom).Overlaps(panel)) {
            continue;
        }

        if (auto arranged = entry.element->ArrangeIfNeeded(geometry.MakeChild(
                size, ui::AffineTransform2D{zoom, 0, 0, zoom, corner.x, corner.y}, {}, {}));
            !arranged) {
            return arranged;
        }

        if (auto pushed = nextVisible_.TryPushBack(SharedPtr<ui::Element>(entry.element));
            !pushed) {
            return pushed;
        }
    }

    if (TakeVisibleElements(visible_, nextVisible_)) {
        InvalidatePaintPlan();
    }

    return Result<void>::Success();
}

Span<const SharedPtr<ui::Element>> GraphCaptionLayer::PaintChildren() const noexcept {
    return visible_.View();
}

} // namespace rocks::editor
