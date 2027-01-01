#include "../Effects/GlassBackground.h"

#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

Result<void> Frame::Construct(Args&& args) noexcept {
    auto status = args.content.AttachTo(*this);
    if (status) {
        status = SetBrush(args.brush);
    }

    if (status) {
        status = SetPadding(args.padding);
    }

    if (status) {
        BindColor(Move(args.color));
        BindDesiredSize(Move(args.desiredSize));
        SetContentAlignment(args.horizontalAlignment.ValueOr(horizontal_),
                            args.verticalAlignment.ValueOr(vertical_));
    }

    return status;
}

Frame::Frame(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), color_(*this, {1, 1, 1, 1}),
      desiredSize_(*this, {}) {
}

Result<void> Frame::TryAddChild(const SharedPtr<Element>& child) noexcept {
    if (ChildCount() != 0) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return Element::TryAddChild(child);
}

Result<void> Frame::SetBrush(const Brush& brush) noexcept {
    if (!brush.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (brush_ != brush || styleBrush_) {
        brush_ = brush;
        styleBrush_ = {};
        InvalidatePaint();
    }

    return Result<void>::Success();
}

Result<void> Frame::SetStyleBrush(const StyleBrush& brush) noexcept {
    if (brush.mode != BrushMode::None && !brush.Resolve(DefaultThemeColors(), {}).IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!styleBrush_ || *styleBrush_ != brush) {
        styleBrush_ = brush;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

const Optional<StyleBrush>& Frame::GetStyleBrush() const noexcept {
    return styleBrush_;
}

const Brush& Frame::GetBrush() const noexcept {
    return brush_;
}

void Frame::SetColor(LinearColor color) noexcept {
    color_.Set(color);
}

void Frame::BindColor(Bindable<LinearColor> source) noexcept {
    color_.Assign(Move(source));
}

LinearColor Frame::GetColor() const noexcept {
    return color_.Get();
}

void Frame::SetDesiredSize(Vec2 size) noexcept {
    desiredSize_.Set(size);
}

void Frame::BindDesiredSize(Bindable<Vec2> source) noexcept {
    desiredSize_.Assign(Move(source));
}

Vec2 Frame::GetDesiredSizeMinimum() const noexcept {
    return desiredSize_.Get();
}

Vec4 Frame::GetPadding() const noexcept {
    return padding_;
}

Result<void> Frame::SetPadding(Vec4 padding) noexcept {
    if (!padding.IsFinite() || padding.x < 0 || padding.y < 0 || padding.z < 0 || padding.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (padding_ != padding) {
        padding_ = padding;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

Vec2 Frame::ComputeDesiredSize(float) const noexcept {
    const Element* child = ChildAt(0);
    const Vec2 childSize = child != nullptr && child->GetVisibility() != Visibility::Collapsed
                               ? child->SlotDesiredSize()
                               : Vec2{};
    const Vec2 size(childSize.x + padding_.x + padding_.z, childSize.y + padding_.y + padding_.w);
    return Vec2(math::Max(size.x, desiredSize_.Get().x), math::Max(size.y, desiredSize_.Get().y));
}

Vec2 Frame::MeasureForWidth(float width) noexcept {
    Element* child = ChildAt(0);
    if (child == nullptr || child->GetVisibility() == Visibility::Collapsed) {
        return GetDesiredSize();
    }

    const float inner = math::Max(0.0f, width - padding_.x - padding_.z);
    const Vec2 measured = child->MeasureInSlot(inner, horizontal_ == StackAlignment::Fill);
    return {math::Max(measured.x + padding_.x + padding_.z, desiredSize_.Get().x),
            math::Max(measured.y + padding_.y + padding_.w, desiredSize_.Get().y)};
}

void Frame::SetContentAlignment(StackAlignment horizontal, StackAlignment vertical) noexcept {
    if (horizontal_ != horizontal || vertical_ != vertical) {
        horizontal_ = horizontal;
        vertical_ = vertical;
        InvalidateArrangement();
    }
}

namespace {

// 한 축에서 내용의 크기와 시작 위치를 정한다(Fill은 칸 전체). 가운데는 UE AlignChild와 같이 여백
// 차이(before - after)의 절반만큼 더 민다(LayoutUtils.h 664행 — 47.6절).
void PlaceAxis(StackAlignment alignment, float area, float desired, float before, float after,
               float& size, float& start) noexcept {
    if (alignment == StackAlignment::Fill) {
        size = area;
        start = 0;
        return;
    }

    size = math::Min(area, desired);
    start = alignment == StackAlignment::Start    ? 0.0f
            : alignment == StackAlignment::Center ? (area - size + before - after) * 0.5f
                                                  : area - size;
}

} // namespace

Result<void> Frame::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    Element* child = ChildAt(0);
    if (child != nullptr && child->GetVisibility() != Visibility::Collapsed) {
        // RTL이면 여백 좌우와 가로 Start·End를 바꾼다(UE SBorder
        // ArrangeSingleChild(GSlateFlowDirection) — 47.3.2절).
        // 파생 호스트가 흐름 방향을 읽지 않으면(UE SWindowTitleBarArea) SlotFlowDirection을
        // 재정의한다.
        const bool rightToLeft = SlotFlowDirection() == FlowDirection::RightToLeft;
        const float left = rightToLeft ? padding_.z : padding_.x;
        const float right = rightToLeft ? padding_.x : padding_.z;
        StackAlignment horizontal = horizontal_;
        if (rightToLeft && horizontal == StackAlignment::Start) {
            horizontal = StackAlignment::End;
        } else if (rightToLeft && horizontal == StackAlignment::End) {
            horizontal = StackAlignment::Start;
        }

        const Vec2 area(math::Max(0.0f, geometry.size.x - padding_.x - padding_.z),
                        math::Max(0.0f, geometry.size.y - padding_.y - padding_.w));
        // 늘리지 않는 축이 있으면 이 폭에서 잰 크기로 놓는다(Docs/Design/UiToolkit 20.19절).
        const bool fillsWidth = horizontal == StackAlignment::Fill;
        const Vec2 desired = fillsWidth && vertical_ == StackAlignment::Fill
                                 ? area
                                 : child->MeasureInSlot(area.x, fillsWidth);
        Vec2 size;
        Vec2 start;
        PlaceAxis(horizontal, area.x, desired.x, left, right, size.x, start.x);
        PlaceAxis(vertical_, area.y, desired.y, padding_.y, padding_.w, size.y, start.y);
        const AffineTransform2D offset{1, 0, 0, 1, left + start.x, padding_.y + start.y};
        return child->ArrangeInSlot(GetGeometry().MakeChild(size, offset, {}, {}));
    }

    return Result<void>::Success();
}

Result<void> Frame::SetGlass(const Optional<GlassStyle>& style) noexcept {
    if (style ? glass_ && *glass_ == *style : !glass_) {
        return Result<void>::Success();
    }

    if (style && !IsValidGlassStyle(*style)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!style) {
        glass_.Reset();
    } else if (glass_) {
        *glass_ = *style;
    } else {
        auto made = UniquePtr<GlassStyle>::TryMake(allocator_, *style);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        glass_ = Move(made.Value());
    }

    InvalidatePaint();
    return Result<void>::Success();
}

const GlassStyle* Frame::GetGlass() const noexcept {
    return glass_.Get();
}

Result<void> Frame::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Brush brush =
        styleBrush_ ? styleBrush_->Resolve(list.Theme(), list.ColorContext()) : brush_;
    return glass_ ? AddGlassBackground(list, GetGeometry(), brush, *glass_, color_.Get(), layer)
                  : list.TryAddBrush(GetGeometry(), brush, color_.Get(), layer);
}

} // namespace rocks::ui
