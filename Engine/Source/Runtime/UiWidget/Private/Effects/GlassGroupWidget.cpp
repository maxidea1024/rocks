#include <UiWidget/Effects/GlassGroupWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Effects/GlassGroupWidget.h>
#include <UiFramework/Effects/GlassGroup.h>

namespace rocks::ui {

TypeId GlassGroupWidget::SlotType() const noexcept {
    return GeneratedType<GlassGroupWidgetSlot>::Id();
}

GlassGroupWidget::GlassGroupWidget(Allocator& allocator) noexcept : ContentWidget(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

Result<SharedPtr<Element>> GlassGroupWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<GlassGroup>(allocator);
}

Result<void> GlassGroupWidget::SetStyle(const GlassStyle& style) noexcept {
    if (!IsValidGlassStyle(style)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    style_ = style;
    styleExplicit_ = true;
    if (auto live = CachedElement()) {
        return StaticElementCast<GlassGroup>(*live).SetStyle(style);
    }

    return Result<void>::Success();
}

void GlassGroupWidget::UseThemeStyle() noexcept {
    styleExplicit_ = false;
    if (auto live = CachedElement()) {
        StaticElementCast<GlassGroup>(*live).UseThemeStyle();
    }
}

void GlassGroupWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    auto& native = StaticElementCast<GlassGroup>(element);
    if (styleExplicit_) {
        report.Check("style", native.SetStyle(style_));
    } else {
        native.UseThemeStyle();
    }
}

} // namespace rocks::ui
