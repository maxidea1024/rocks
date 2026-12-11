#include <UiWidget/Effects/ShadowBoxWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Effects/ShadowBoxWidget.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogShadowWidget{"UiWidget.ShadowBox"};
// 애셋에 저장한 모양 값의 상한(마지막 ShadowShape 값)이다.
constexpr uint8 LastShadowShape = static_cast<uint8>(ShadowShape::Content);

} // namespace

TypeId ShadowBoxWidget::SlotType() const noexcept {
    return GeneratedType<ShadowBoxWidgetSlot>::Id();
}

ShadowBoxWidget::ShadowBoxWidget(Allocator& allocator) noexcept : ContentWidget(allocator) {
}

Result<SharedPtr<Element>> ShadowBoxWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<ShadowBox>(allocator);
}

Result<void> ShadowBoxWidget::SetShadow(const BoxShadow& shadow) noexcept {
    if (!shadow.IsValid() || shadow.color.source != ColorSource::Specified ||
        (GetShape() == ShadowShape::Content && shadow.spread != 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        if (auto applied = StaticElementCast<ShadowBox>(*live).SetShadow(shadow); !applied) {
            return applied;
        }
    }

    shadowOffset_ = shadow.offset;
    shadowBlur_ = shadow.blur;
    shadowSpread_ = shadow.spread;
    shadowColor_ = shadow.color.value;
    return Result<void>::Success();
}

BoxShadow ShadowBoxWidget::GetShadow() const noexcept {
    return {.offset = shadowOffset_,
            .blur = shadowBlur_,
            .spread = shadowSpread_,
            .color = ColorRef::Specified(shadowColor_)};
}

Result<void> ShadowBoxWidget::SetCornerRadius(Vec4 corners) noexcept {
    if (!corners.IsFinite() || corners.x < 0 || corners.y < 0 || corners.z < 0 || corners.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        if (auto applied = StaticElementCast<ShadowBox>(*live).SetCornerRadius(corners); !applied) {
            return applied;
        }
    }

    cornerRadius_ = corners;
    return Result<void>::Success();
}

Vec4 ShadowBoxWidget::GetCornerRadius() const noexcept {
    return cornerRadius_;
}

Result<void> ShadowBoxWidget::SetShape(ShadowShape shape) noexcept {
    if (static_cast<uint8>(shape) > LastShadowShape ||
        (shape == ShadowShape::Content && shadowSpread_ != 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        if (auto applied = StaticElementCast<ShadowBox>(*live).SetShape(shape); !applied) {
            return applied;
        }
    }

    shape_ = static_cast<uint8>(shape);
    return Result<void>::Success();
}

ShadowShape ShadowBoxWidget::GetShape() const noexcept {
    return shape_ <= LastShadowShape ? static_cast<ShadowShape>(shape_) : ShadowShape::Box;
}

void ShadowBoxWidget::ApplyProperties(Element& element) noexcept {
    auto& native = StaticElementCast<ShadowBox>(element);
    // 손으로 고친 애셋 값은 요소 상태와 상관없이 같은 규칙으로 읽는다(45.6절 12항): 모르는 모양은
    // Box, Content의 spread는 0(drop-shadow에는 spread가 없다). 둘 다 Warning으로 알린다.
    const bool unknownShape = shape_ > LastShadowShape;
    const ShadowShape shape = GetShape();
    BoxShadow shadow = GetShadow();
    const bool contentSpread = shape == ShadowShape::Content && shadow.spread != 0;
    if (contentSpread) {
        shadow.spread = 0;
    }

    const Result<void> radius = native.SetCornerRadius(cornerRadius_);
    // spread 제약 때문에 Content로 갈 때는 그림자를 먼저, Box로 갈 때는 모양을 먼저 넣는다.
    Result<void> shaped = Result<void>::Success();
    Result<void> shadowed = Result<void>::Success();
    if (shape == ShadowShape::Content) {
        shadowed = native.SetShadow(shadow);
        shaped = native.SetShape(shape);
    } else {
        shaped = native.SetShape(shape);
        shadowed = native.SetShadow(shadow);
    }

    if (!unknownShape && !contentSpread && radius && shaped && shadowed) {
        // 값이 바로잡히면 다음 잘못된 값을 다시 알린다.
        invalidWarned_ = false;
        return;
    }

    if (invalidWarned_) {
        return;
    }

    invalidWarned_ = true;
    Log::Warning(LogShadowWidget,
                 "Shadow box widget has invalid values: shape {Shape} is read as {AppliedShape}, "
                 "spread {Spread} is read as {AppliedSpread}; values that still fail keep the "
                 "element's previous value (corner radius {Radius}, shape {ShapeError}, shadow "
                 "{ShadowError})",
                 shape_, shape == ShadowShape::Content ? StringView("Content") : StringView("Box"),
                 shadowSpread_, shadow.spread,
                 ErrorCodeName(radius ? ErrorCode::None : radius.Error()),
                 ErrorCodeName(shaped ? ErrorCode::None : shaped.Error()),
                 ErrorCodeName(shadowed ? ErrorCode::None : shadowed.Error()));
}

} // namespace rocks::ui
