#include <ToolElements/Drawers/SideDrawerArea.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

namespace {

// 내용과 칸 사이에 보이는 선의 폭과, 그 둘레에서 끌 수 있는 폭이다.
constexpr float LineWidth = 2;
constexpr float GrabWidth = 8;

} // namespace

Result<void> SideDrawerArea::SetContent(const SharedPtr<Element>& content) noexcept {
    if (content_) {
        RemoveChild(*content_);
    }

    content_ = content;
    return content_ ? TryAddChild(content_) : Result<void>::Success();
}

Result<void> SideDrawerArea::SetSide(const SharedPtr<Element>& side,
                                     const SharedPtr<Element>& head) noexcept {
    if (side == side_ && head == head_) {
        return Result<void>::Success();
    }

    if (resizing_) {
        EndResize();
    }

    if (side_) {
        RemoveChild(*side_);
    }

    if (head_) {
        RemoveChild(*head_);
    }

    side_ = side;
    head_ = side ? head : SharedPtr<Element>();
    SetHighlighted(false);
    InvalidateLayout();
    if (!side_) {
        return Result<void>::Success();
    }

    // 머리가 먼저라 Tab도 머리부터 간다.
    Result<void> added = head_ ? TryAddChild(head_) : Result<void>::Success();
    if (added) {
        added = TryAddChild(side_);
    }

    if (!added) {
        if (head_ && head_->Parent() == this) {
            RemoveChild(*head_);
        }

        side_.Reset();
        head_.Reset();
    }

    return added;
}

void SideDrawerArea::SetWidth(float width) noexcept {
    const float wanted = math::Max(width, minWidth_);
    if (wanted != width_) {
        width_ = wanted;
        InvalidateArrangement();
    }
}

void SideDrawerArea::SetMinWidth(float width) noexcept {
    minWidth_ = math::Max(0.0f, width);
    SetWidth(width_);
}

void SideDrawerArea::SetOnWidthChanged(Delegate<void(float)>&& callback) noexcept {
    widthChanged_ = Move(callback);
}

bool SideDrawerArea::HasSide() const noexcept {
    return side_ && side_->GetVisibility() != Visibility::Collapsed;
}

float SideDrawerArea::ShownWidth() const noexcept {
    const float total = GetGeometry().size.x - LineWidth;
    const float room = math::Max(minWidth_, total - MinContentWidth);
    return math::Max(0.0f, math::Min(math::Min(width_, room), total));
}

Vec2 SideDrawerArea::ComputeDesiredSize(float) const noexcept {
    Vec2 size = content_ ? content_->GetDesiredSize() : Vec2{};
    if (HasSide()) {
        size.x += LineWidth + width_;
        size.y = math::Max(size.y,
                           side_->GetDesiredSize().y + (head_ ? head_->GetDesiredSize().y : 0.0f));
    }

    return size;
}

Result<void> SideDrawerArea::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const bool split = HasSide();
    const float width = split ? ShownWidth() : 0;
    const float left = split ? geometry.size.x - width : geometry.size.x;
    if (content_) {
        const float room = math::Max(0.0f, split ? left - LineWidth : left);
        auto arranged =
            content_->ArrangeIfNeeded(geometry.MakeChild({room, geometry.size.y}, {}, {}, {}));
        if (!arranged) {
            return arranged;
        }
    }

    if (!split) {
        return Result<void>::Success();
    }

    const float top = head_ ? math::Min(head_->GetDesiredSize().y, geometry.size.y) : 0.0f;
    if (head_) {
        auto arranged =
            head_->ArrangeIfNeeded(geometry.MakeChild({width, top}, {1, 0, 0, 1, left, 0}, {}, {}));
        if (!arranged) {
            return arranged;
        }
    }

    return side_->ArrangeIfNeeded(
        geometry.MakeChild({width, geometry.size.y - top}, {1, 0, 0, 1, left, top}, {}, {}));
}

Result<void> SideDrawerArea::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    if (!HasSide()) {
        return Result<void>::Success();
    }

    const Vec2 size = GetGeometry().size;
    const StyleBrush brush =
        StyleBrush::Color(highlighted_ || resizing_ ? ThemeSlot::Primary : ThemeSlot::Background);
    return list.TryAddBrush(
        GetGeometry().MakeChild({LineWidth, size.y},
                                {1, 0, 0, 1, size.x - ShownWidth() - LineWidth, 0}, {}, {}),
        brush.Resolve(list.Theme(), list.ColorContext()), LinearColor{1, 1, 1, 1}, layer);
}

bool SideDrawerArea::IsOnEdge(Vec2 position, Vec2& local) const noexcept {
    AffineTransform2D inverse;
    if (!HasSide() || !GetGeometry().render.TryInverse(inverse)) {
        return false;
    }

    local = inverse.Apply(position);
    const float edge = GetGeometry().size.x - ShownWidth() - LineWidth * 0.5f;
    return math::Abs(local.x - edge) <= GrabWidth * 0.5f && local.y >= 0 &&
           local.y <= GetGeometry().size.y;
}

bool SideDrawerArea::IsResizedBy(PointerSource source, uint32 user, uint32 pointer) const noexcept {
    return resizing_ && source == resizeSource_ && user == resizeUser_ && pointer == resizePointer_;
}

void SideDrawerArea::SetHighlighted(bool highlighted) noexcept {
    if (highlighted != highlighted_) {
        highlighted_ = highlighted;
        InvalidatePaint();
    }
}

void SideDrawerArea::EndResize() noexcept {
    resizing_ = false;
    InvalidatePaint();
    if (!resized_) {
        return;
    }

    // 창이 좁아 다 주지 못한 폭은 기억하지 않는다. 보이던 폭이 사용자가 정한 것이다.
    width_ = math::Max(minWidth_, ShownWidth());
    widthChanged_.ExecuteIfBound(width_);
}

PointerReply SideDrawerArea::OnPreviewPointerDown(const PointerEvent& event) noexcept {
    const bool primary =
        event.source == PointerSource::Touch || event.button == input::MouseButton::Left;
    Vec2 local{};
    // 끄는 자리가 양쪽 내용과 겹쳐도 먼저 받는다.
    if (!primary || resizing_ || !IsOnEdge(event.position, local)) {
        return Element::OnPreviewPointerDown(event);
    }

    grab_ = GetGeometry().size.x - ShownWidth() - local.x;
    resizing_ = true;
    resized_ = false;
    resizeSource_ = event.source;
    resizeUser_ = event.userId;
    resizePointer_ = event.pointerId;
    InvalidatePaint();
    return {.handled = true, .capture = true};
}

PointerReply SideDrawerArea::OnPointerEvent(const PointerEvent& event) noexcept {
    Vec2 local{};
    const bool onEdge = IsOnEdge(event.position, local);
    if (event.type == PointerEventType::Move) {
        if (IsResizedBy(event.source, event.userId, event.pointerId)) {
            const float before = width_;
            SetWidth(GetGeometry().size.x - local.x - grab_);
            resized_ = resized_ || width_ != before;
            return {.handled = true};
        }

        SetHighlighted(onEdge);
    } else if ((event.type == PointerEventType::Up || event.type == PointerEventType::Cancel) &&
               IsResizedBy(event.source, event.userId, event.pointerId)) {
        EndResize();
        SetHighlighted(onEdge && event.type == PointerEventType::Up);
        return {.handled = true, .releaseCapture = true};
    }

    return Element::OnPointerEvent(event);
}

void SideDrawerArea::OnMouseLeave(uint32 user) noexcept {
    if (!resizing_) {
        SetHighlighted(false);
    }

    Element::OnMouseLeave(user);
}

void SideDrawerArea::OnPointerCaptureLost(PointerSource source, uint32 userId,
                                          uint32 pointerId) noexcept {
    if (IsResizedBy(source, userId, pointerId)) {
        EndResize();
    }

    Element::OnPointerCaptureLost(source, userId, pointerId);
}

input::MouseCursor SideDrawerArea::QueryMouseCursor(Vec2 position) const noexcept {
    Vec2 local{};
    return resizing_ || IsOnEdge(position, local) ? input::MouseCursor::ResizeHorizontal
                                                  : Element::QueryMouseCursor(position);
}

} // namespace rocks::ui
