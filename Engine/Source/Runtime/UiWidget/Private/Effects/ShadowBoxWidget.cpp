#include <UiWidget/Effects/ShadowBoxWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Effects/ShadowBoxWidget.h>

namespace rocks::ui {

namespace {

// 그림자 값을 만드는 필드다(적용 보고 이름).
constexpr StringView ShadowFields("shadowOffset/shadowBlur/shadowSpread/shadowColor");

// 애셋에 저장한 모양 값의 상한(마지막 ShadowShape 값)이다.
constexpr uint8 LastShadowShape = static_cast<uint8>(ShadowShape::Content);

} // namespace

TypeId ShadowBoxWidget::SlotType() const noexcept {
    return GeneratedType<ShadowBoxWidgetSlot>::Id();
}

ShadowBoxWidget::ShadowBoxWidget(Allocator& allocator) noexcept : ContentWidget(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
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

    shape_ = ToWidgetShadowShape(shape);
    return Result<void>::Success();
}

ShadowShape ShadowBoxWidget::GetShape() const noexcept {
    return ToElement(shape_);
}

void ShadowBoxWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    auto& native = StaticElementCast<ShadowBox>(element);
    // 손으로 고친 애셋 값은 요소 상태와 상관없이 같은 규칙으로 읽는다(45.6절 12항): Content의
    // spread는 0이다(drop-shadow에는 spread가 없다). 적용 보고에 적는다(46.7절). 모르는 모양 값은
    // 리플렉션이 쓰기·읽기에서 막는다(선언된 enumerator만 받는다 — 46.2절).
    const ShadowShape shape = GetShape();
    BoxShadow shadow = GetShadow();
    if (shape == ShadowShape::Content && shadow.spread != 0) {
        shadow.spread = 0;
        report.Corrected("shadowSpread");
    }

    report.Check("cornerRadius", native.SetCornerRadius(cornerRadius_));
    // spread 제약 때문에 Content로 갈 때는 그림자를 먼저, Box로 갈 때는 모양을 먼저 넣는다.
    if (shape == ShadowShape::Content) {
        report.Check(ShadowFields, native.SetShadow(shadow));
        report.Check("shape", native.SetShape(shape));
    } else {
        report.Check("shape", native.SetShape(shape));
        report.Check(ShadowFields, native.SetShadow(shadow));
    }
}

} // namespace rocks::ui
