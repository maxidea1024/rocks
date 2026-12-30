#include <UiWidget/Extensions/WidgetTemplateExtension.h>

namespace rocks::ui {

Result<ViewModelCreation>
WidgetTemplateExtension::FindViewModelCreation(StringView) const noexcept {
    return Result<ViewModelCreation>::Failure(ErrorCode::NotFound);
}

Result<TypeId> WidgetTemplateExtension::FindViewModelType(StringView) const noexcept {
    return Result<TypeId>::Failure(ErrorCode::NotFound);
}

Result<Span<const TypeId>> WidgetTemplateExtension::FindListItemTypes(usize) const noexcept {
    return Result<Span<const TypeId>>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::ui
