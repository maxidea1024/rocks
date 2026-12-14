#include <UiFramework/Layout/FitBox.h>

namespace rocks::ui {

namespace {

double ConstrainScale(double scale, FitDirection direction) noexcept {
    if (direction == FitDirection::ShrinkOnly) {
        return math::Min(1.0, scale);
    }

    if (direction == FitDirection::GrowOnly) {
        return math::Max(1.0, scale);
    }

    return scale;
}

} // namespace

FitBox::FitBox(Allocator& allocator) noexcept : Element(allocator) {
}

Result<void> FitBox::TryAddChild(const SharedPtr<Element>& child) noexcept {
    if (ChildCount() != 0) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return Element::TryAddChild(child);
}

void FitBox::SetFit(FitMode mode, FitDirection direction) noexcept {
    if (mode_ == mode && direction_ == direction) {
        return;
    }

    // User·FitWidth·FitHeight는 원하는 크기가 배율을 따른다(ComputeDesiredSize).
    const auto sizesWithScale = [](FitMode fit) noexcept {
        return fit == FitMode::User || fit == FitMode::FitWidth || fit == FitMode::FitHeight;
    };
    if (sizesWithScale(mode_) || sizesWithScale(mode)) {
        InvalidateLayout();
    } else {
        InvalidateArrangement();
    }

    mode_ = mode;
    direction_ = direction;
    measuredFitScale_ = 0;
}

Result<void> FitBox::SetUserScale(float scale) noexcept {
    if (!math::IsFinite(scale) || scale < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (userScale_ != scale) {
        userScale_ = scale;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

Result<void> FitBox::SetAlignment(Vec2 alignment) noexcept {
    if (!alignment.IsFinite() || alignment.x < 0 || alignment.x > 1 || alignment.y < 0 ||
        alignment.y > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (alignment_ != alignment || fillHorizontal_ || fillVertical_) {
        alignment_ = alignment;
        fillHorizontal_ = false;
        fillVertical_ = false;
        InvalidateArrangement();
    }

    return Result<void>::Success();
}

void FitBox::SetAlignment(StackAlignment horizontal, StackAlignment vertical) noexcept {
    const auto fraction = [](StackAlignment alignment) noexcept {
        switch (alignment) {
        case StackAlignment::Center:
            return 0.5f;
        case StackAlignment::End:
            return 1.0f;
        case StackAlignment::Fill:
        case StackAlignment::Start:
            break;
        }

        return 0.0f;
    };
    const Vec2 alignment(fraction(horizontal), fraction(vertical));
    const bool fillHorizontal = horizontal == StackAlignment::Fill;
    const bool fillVertical = vertical == StackAlignment::Fill;
    if (alignment_ != alignment || fillHorizontal_ != fillHorizontal ||
        fillVertical_ != fillVertical) {
        alignment_ = alignment;
        fillHorizontal_ = fillHorizontal;
        fillVertical_ = fillVertical;
        InvalidateArrangement();
    }
}

void FitBox::SetIgnoreInheritedScale(bool ignore) noexcept {
    if (ignoreInheritedScale_ != ignore) {
        ignoreInheritedScale_ = ignore;
        InvalidateLayout();
    }
}

Vec2 FitBox::DesiredFactor(float layoutScale) const noexcept {
    // UE SScaleBox::ComputeDesiredSize와 같다. 배율이 배치 영역과 관계없는 User·None·Fill은 원하는
    // 크기에 그 배율을 곱하고(배율 무시면 부모 배율로 나눈 값), 영역을 보는 Fit·Cover는 자연 크기를
    // 그대로 원한다. 한 축만 맞추는 방식은 다른 축에 지난 배율을 곱한다.
    const double inherited = ignoreInheritedScale_ && layoutScale > 0 ? layoutScale : 1.0;
    switch (mode_) {
    case FitMode::User: {
        const float factor = static_cast<float>(userScale_ / inherited);
        return {factor, factor};
    }
    case FitMode::None:
    case FitMode::Fill: {
        const float factor = static_cast<float>(1.0 / inherited);
        return {factor, factor};
    }
    case FitMode::FitWidth:
        return {1, measuredFitScale_ > 0 ? measuredFitScale_ : 1};
    case FitMode::FitHeight:
        return {measuredFitScale_ > 0 ? measuredFitScale_ : 1, 1};
    case FitMode::Fit:
    case FitMode::Cover:
        break;
    }

    return {1, 1};
}

Vec2 FitBox::ComputeDesiredSize(float scale) const noexcept {
    const Element* child = ChildAt(0);
    if (!child || child->GetVisibility() == Visibility::Collapsed) {
        return {};
    }

    const Vec2 desired = child->GetDesiredSize();
    const Vec2 factor = DesiredFactor(scale);
    return {desired.x * factor.x, desired.y * factor.y};
}

Result<void> FitBox::Arrange(const Geometry& geometry) noexcept {
    if (!geometry.size.IsFinite() || geometry.size.x < 0 || geometry.size.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SetGeometry(geometry);
    Element* child = ChildAt(0);
    if (!child || child->GetVisibility() == Visibility::Collapsed) {
        return Result<void>::Success();
    }

    // 지난 배율로 측정한 자식 크기를 다시 맞추면 프레임마다 배율이 흔들릴 수 있다.
    // 부모 측정 때 저장한 자연 크기를 배치의 기준으로 사용한다.
    const float parentScale = MeasuredLayoutScale();
    const double inherited = ignoreInheritedScale_ && parentScale > 0 ? parentScale : 1.0;
    Vec2 local = child->GetDesiredSize();
    if (parentScale > 0) {
        // 원하는 크기에 곱했던 배율을 되돌려 자연 크기로 맞춘다(DesiredFactor).
        const Vec2 measured = DesiredFactor(parentScale);
        if (measured.x > 0 && measured.y > 0) {
            const Vec2 desired = GetDesiredSize();
            local = {desired.x / measured.x, desired.y / measured.y};
        }
    }

    // User 배율에는 방향 제한을 쓰지 않는다(UE SScaleBox::ComputeContentScale UserSpecified).
    double scale = mode_ == FitMode::User ? userScale_ : 1.0;
    if (mode_ == FitMode::Fill) {
        local = geometry.size;
    } else if (mode_ != FitMode::User && local.x > 0 && local.y > 0) {
        const double x = static_cast<double>(geometry.size.x) / local.x;
        const double y = static_cast<double>(geometry.size.y) / local.y;
        switch (mode_) {
        case FitMode::Fit:
            scale = math::Min(x, y);
            break;
        case FitMode::FitWidth:
            scale = x;
            break;
        case FitMode::FitHeight:
            scale = y;
            break;
        case FitMode::Cover:
            scale = math::Max(x, y);
            break;
        default:
            break;
        }

        scale = ConstrainScale(scale, direction_);
    }

    // 배율 무시는 모든 방식에 적용한다(UE SScaleBox::CustomPrepass). 원하는 크기가 0인 축이 있어
    // 배율 1로 남은 경우도 나눈다.
    scale /= inherited;

    // 한 축만 맞추는 방식은 다른 축이 배율만큼 늘어난 크기를 원한다. 배율이 바뀌면 부모가 다음
    // 측정에서 새 원하는 크기를 보게 한다(UE도 지난 그리기 영역으로 다음 prepass를 한다).
    if (mode_ == FitMode::FitWidth || mode_ == FitMode::FitHeight) {
        const float fitScale = static_cast<float>(scale);
        if (fitScale != measuredFitScale_) {
            measuredFitScale_ = fitScale;
            InvalidateLayout();
        }
    }

    const float factor = static_cast<float>(scale);
    // Fill 방식은 정렬 없이 영역 크기의 자식을 원점에 둔다(배율 무시면 배율은 1/부모 배율).
    Vec2 offset = mode_ == FitMode::Fill ? Vec2{} : (geometry.size - local * factor) * alignment_;
    // Fill 축은 배율을 그대로 둔 채 자식이 영역 전체를 덮게 한다(UE SScaleBox::OnArrangeChildren).
    if (mode_ != FitMode::Fill && factor > 0) {
        if (fillHorizontal_) {
            local.x = geometry.size.x / factor;
            offset.x = 0;
        }

        if (fillVertical_) {
            local.y = geometry.size.y / factor;
            offset.y = 0;
        }
    }

    if (!math::IsFinite(factor) || !offset.IsFinite() || !local.IsFinite()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    if (factor > 0 && parentScale > 0) {
        auto measured = child->Prepass(parentScale * factor);
        if (!measured) {
            return measured;
        }
    }

    const AffineTransform2D transform{factor, 0, 0, factor, offset.x, offset.y};
    return child->ArrangeIfNeeded(GetGeometry().MakeChild(local, transform, {}, {}));
}

} // namespace rocks::ui
