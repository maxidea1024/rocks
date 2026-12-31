#include <UiFramework/Layout/WrapStack.h>

namespace rocks::ui {

namespace wrap_stack_file {

// Fill 줄 정렬에서 간격을 뺀 줄 폭이 0으로 보는 한계다(UE FMath::IsNearlyZero 기본값).
constexpr double LineFillEpsilon = 1e-8;

} // namespace wrap_stack_file

bool WrapSlot::IsValid() const noexcept {
    return math::IsFinite(fillLineWhenSizeLessThan) && fillLineWhenSizeLessThan >= 0 &&
           placement.IsValid();
}

WrapStack::WrapStack(Allocator& allocator, StackDirection direction) noexcept
    : Element(allocator), slots_(allocator), direction_(direction) {
}

Result<void> WrapStack::TryAddChild(const SharedPtr<Element>& child) noexcept {
    return TryAddSlot(child, {});
}

Result<void> WrapStack::TryAddSlot(const SharedPtr<Element>& child, WrapSlot slot) noexcept {
    if (!slot.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto stored = slots_.TryPushBack(slot);
    if (!stored) {
        return stored;
    }

    auto added = Element::TryAddChild(child);
    if (!added) {
        (void)slots_.TryRemoveAt(slots_.Size() - 1);
    }

    return added;
}

Result<void> WrapStack::SetSlot(Element& child, const WrapSlot& slot) noexcept {
    if (!slot.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize i = 0; i < ChildCount(); ++i) {
        if (ChildAt(i) == &child) {
            slots_[i] = slot;
            InvalidateLayout();
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

bool WrapStack::RemoveChild(Element& child) noexcept {
    for (usize i = 0; i < ChildCount(); ++i) {
        if (ChildAt(i) == &child) {
            (void)slots_.TryRemoveAt(i);
            return Element::RemoveChild(child);
        }
    }

    return false;
}

Result<void> WrapStack::SetPreferredExtent(float extent) noexcept {
    if (!math::IsFinite(extent) || extent < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (preferredExtent_ != extent) {
        preferredExtent_ = extent;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

Result<void> WrapStack::SetSpacing(Vec2 spacing) noexcept {
    if (!spacing.IsFinite() || spacing.x < 0 || spacing.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (spacing_ != spacing) {
        spacing_ = spacing;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

void WrapStack::SetUseAllottedSize(bool enabled) noexcept {
    if (useAllottedSize_ != enabled) {
        useAllottedSize_ = enabled;
        hasAllottedExtent_ = false;
        InvalidateLayout();
    }
}

void WrapStack::SetLineAlignment(StackAlignment alignment) noexcept {
    if (lineAlignment_ != alignment) {
        lineAlignment_ = alignment;
        InvalidateArrangement();
    }
}

FlowDirection WrapStack::SlotFlowDirection() const noexcept {
    return FlowDirection::LeftToRight;
}

WrapStack::Line WrapStack::MeasureLine(usize begin, float limit) const noexcept {
    const bool vertical = direction_ == StackDirection::Vertical;
    const float gap = vertical ? spacing_.y : spacing_.x;
    const usize count = ChildCount();
    Line line{begin, count, 0, 0, 0};

    for (; line.end < count; ++line.end) {
        const Element* child = ChildAt(line.end);
        if (child->GetVisibility() == Visibility::Collapsed) {
            continue;
        }

        const auto& slot = slots_[line.end];
        const Vec2 desired = slot.placement.PaddedSize(child->GetDesiredSize());
        const bool wholeLine = !slot.forceNewLine && limit < slot.fillLineWhenSizeLessThan;
        const float wanted = vertical ? desired.y : desired.x;
        const float length = wholeLine            ? limit
                             : slot.shrinksToLine ? math::Min(wanted, limit)
                                                  : wanted;
        if (line.last != count) {
            if (slot.forceNewLine || wholeLine || line.length + gap + length > limit) {
                break;
            }

            line.length += gap;
            line.gaps += gap;
        }

        line.length += length;
        line.breadth = math::Max(line.breadth, vertical ? desired.x : desired.y);
        line.last = line.end;
        if (wholeLine) {
            ++line.end;
            break;
        }
    }

    if (line.last != count && slots_[line.last].fillEmptySpace) {
        line.length = limit;
    }

    return line;
}

Vec2 WrapStack::ComputeDesiredSize(float) const noexcept {
    return MeasureLines(useAllottedSize_ && hasAllottedExtent_ ? allottedExtent_
                                                               : preferredExtent_);
}

Vec2 WrapStack::MeasureForWidth(float width) noexcept {
    return useAllottedSize_ && direction_ == StackDirection::Horizontal ? MeasureLines(width)
                                                                        : GetDesiredSize();
}

Vec2 WrapStack::MeasureLines(float limit) const noexcept {
    const bool vertical = direction_ == StackDirection::Vertical;
    double length = 0;
    double breadth = 0;
    for (usize begin = 0; begin < ChildCount();) {
        const Line line = MeasureLine(begin, limit);
        if (line.last == ChildCount()) {
            break;
        }

        if (begin != 0) {
            breadth += vertical ? spacing_.x : spacing_.y;
        }

        length = math::Max(length, line.length);
        breadth += line.breadth;
        begin = line.end;
    }

    const Vec2 size(static_cast<float>(length), static_cast<float>(breadth));
    return vertical ? Vec2(size.y, size.x) : size;
}

Result<void> WrapStack::Arrange(const Geometry& geometry) noexcept {
    if (!geometry.size.IsFinite() || geometry.size.x < 0 || geometry.size.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool vertical = direction_ == StackDirection::Vertical;
    const float extent = vertical ? geometry.size.y : geometry.size.x;
    if (useAllottedSize_ && (!hasAllottedExtent_ || allottedExtent_ != extent)) {
        allottedExtent_ = extent;
        hasAllottedExtent_ = true;
        // 부모의 다음 측정에도 실제 배치에서 결정한 줄 수를 반영한다.
        InvalidateLayout();
    }

    const float limit = useAllottedSize_ ? extent : preferredExtent_;
    SetGeometry(geometry);

    const bool rightToLeft = ComputeFlowDirection() == FlowDirection::RightToLeft;
    double across = 0;
    for (usize begin = 0; begin < ChildCount();) {
        const Line line = MeasureLine(begin, limit);
        // 줄 정렬은 가로 Wrap에만 있다(UE SWrapBox::OnArrangeChildren). shift는 UE LeftStop이다.
        double shift = 0;
        double stretch = 1;
        if (!vertical) {
            switch (lineAlignment_) {
            case StackAlignment::End:
                shift = math::Floor(static_cast<double>(geometry.size.x) - line.length);
                break;
            case StackAlignment::Center:
                shift = math::Floor((static_cast<double>(geometry.size.x) - line.length) / 2);
                break;
            case StackAlignment::Fill: {
                const double content = line.length - line.gaps;
                stretch = math::Abs(content) > wrap_stack_file::LineFillEpsilon
                              ? (static_cast<double>(geometry.size.x) - line.gaps) / content
                              : 0.0;
                break;
            }
            case StackAlignment::Start:
                break;
            }
        }

        double along = 0;
        for (usize i = begin; i < line.end; ++i) {
            Element* child = ChildAt(i);
            if (child->GetVisibility() == Visibility::Collapsed) {
                continue;
            }

            const auto& slot = slots_[i];
            const Vec2 desired = slot.placement.PaddedSize(child->GetDesiredSize());
            float length = vertical ? desired.y : desired.x;
            if (slot.shrinksToLine) {
                length = math::Min(length, limit);
            }

            if ((!slot.forceNewLine && limit < slot.fillLineWhenSizeLessThan) ||
                (i == line.last && slot.fillEmptySpace)) {
                length = static_cast<float>(math::Max(0.0, line.length - along));
            }

            // 오른쪽→왼쪽은 정렬 전 slot 자리를 뒤집는다(UE FinalizeLine — 가로는 줄 길이 한도로).
            // 세로 Wrap은 UE가 높이 한도로 x를 뒤집지만(UE 결함, 47.6절) Rocks는 자기 폭으로
            // 뒤집는다.
            double mainPosition = along;
            double crossPosition = across;
            if (rightToLeft) {
                if (vertical) {
                    crossPosition = static_cast<double>(geometry.size.x) - across - line.breadth;
                } else {
                    mainPosition = static_cast<double>(limit) - along - length;
                }
            }

            const float slotLength = static_cast<float>(length * stretch);
            const Vec2 size =
                vertical ? Vec2(line.breadth, length) : Vec2(slotLength, line.breadth);
            const Vec2 position(static_cast<float>(vertical ? crossPosition : mainPosition + shift),
                                static_cast<float>(vertical ? mainPosition : crossPosition));
            if (!position.IsFinite() || !size.IsFinite()) {
                return Result<void>::Failure(ErrorCode::Overflow);
            }

            const AffineTransform2D offset{1, 0, 0, 1, position.x, position.y};
            auto arranged = slot.placement.ArrangeChild(
                *child, GetGeometry().MakeChild(size, offset, {}, {}), SlotFlowDirection());
            if (!arranged) {
                return arranged;
            }

            // Fill 줄 정렬은 앞 slot이 늘어난 만큼 뒤 slot을 민다(UE LeftStop +=
            // SlotSizeAdjustment).
            shift += static_cast<double>(slotLength) - length;
            along += static_cast<double>(length) + (vertical ? spacing_.y : spacing_.x);
        }

        across += static_cast<double>(line.breadth) + (vertical ? spacing_.x : spacing_.y);
        begin = line.end;
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
