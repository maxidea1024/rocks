#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Layout/SpacerWidget.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

SpacerWidget::SpacerWidget() noexcept {
    // UE USpacer 생성자처럼 자기 hit만 빠지고 자식은 없다(Docs/Design/UiToolkit 46.2절).
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

Result<SharedPtr<Element>> SpacerWidget::BuildElement(ObjectRegistry& objects) noexcept {
    auto& allocator = objects.ObjectAllocator();
    return MakeWidgetElement<SizeBox>(allocator);
}

Result<void> SpacerWidget::SetSize(Vec2 value) noexcept {
    if (!value.IsFinite() || value.x < 0 || value.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    size_ = value;
    if (auto live = CachedElement()) {
        ApplyProperties(*live);
    }

    return Result<void>::Success();
}

Vec2 SpacerWidget::Size() const noexcept {
    return size_;
}

void SpacerWidget::ApplyProperties(Element& element) noexcept {
    auto& native = StaticElementCast<SizeBox>(element);
    (void)native.SetWidthOverride(size_.x);
    (void)native.SetHeightOverride(size_.y);
}

} // namespace rocks::ui
