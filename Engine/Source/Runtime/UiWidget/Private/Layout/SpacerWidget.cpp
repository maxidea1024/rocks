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
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

Vec2 SpacerWidget::Size() const noexcept {
    return size_;
}

void SpacerWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    auto& native = StaticElementCast<SizeBox>(element);
    // 두 축을 모두 넣고, 실패는 필드 하나로 한 번만 적는다.
    const Result<void> width = native.SetWidthOverride(size_.x);
    const Result<void> height = native.SetHeightOverride(size_.y);
    report.Check("size", width ? height : width);
}

} // namespace rocks::ui
