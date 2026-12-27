#include <UiWidget/Layout/ScaleLayerWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Layout/ScaleLayerWidget.h>
#include <UiFramework/Layout/FitBox.h>

namespace rocks::ui {

TypeId ScaleLayerWidget::SlotType() const noexcept {
    return GeneratedType<ScaleLayerWidgetSlot>::Id();
}

ScaleLayerWidget::ScaleLayerWidget(Allocator& allocator) noexcept : ContentWidget(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

Result<SharedPtr<Element>> ScaleLayerWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<FitBox>(allocator);
}

Result<void> ScaleLayerWidget::AttachChild(ObjectRegistry& objects, ObjectHandle handle,
                                           Element& panel,
                                           const SharedPtr<Element>& child) noexcept {
    auto slot = objects.Resolve<ScaleLayerWidgetSlot>(objects.OwnerAccess(), handle);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    // 정렬은 배율을 아는 FitBox가 한다. 자식의 slot 배치는 다른 패널에서 쓰던 값을 지운다(20.10절).
    const SlotPlacement layout = slot.Value().Get().Value()->Layout();
    if (auto cleared = child->SetSlotPlacement({}); !cleared) {
        return cleared;
    }

    StaticElementCast<FitBox>(panel).SetAlignment(layout.horizontal, layout.vertical);
    return panel.TryAddChild(child);
}

Result<void> ScaleLayerWidget::UpdateAlignedSlot(ObjectRegistry& objects, ObjectHandle,
                                                 Element& panel, Element& child,
                                                 const SlotPlacement& layout) noexcept {
    (void)objects;
    if (child.Parent() != &panel) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    StaticElementCast<FitBox>(panel).SetAlignment(layout.horizontal, layout.vertical);
    return Result<void>::Success();
}

Result<void> ScaleLayerWidget::SetFit(FitMode mode, FitDirection direction) noexcept {
    if (mode > FitMode::User || direction > FitDirection::GrowOnly) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fitMode_ = ToWidgetFitMode(mode);
    fitDirection_ = ToWidgetFitDirection(direction);
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

Result<void> ScaleLayerWidget::SetUserScale(float value) noexcept {
    if (!math::IsFinite(value) || value < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    userScale_ = value;
    if (auto live = CachedElement()) {
        return StaticElementCast<FitBox>(*live).SetUserScale(value);
    }

    return Result<void>::Success();
}

void ScaleLayerWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    auto& native = StaticElementCast<FitBox>(element);
    native.SetFit(ToElement(fitMode_), ToElement(fitDirection_));
    report.Check("userScale", native.SetUserScale(userScale_));
}

} // namespace rocks::ui
