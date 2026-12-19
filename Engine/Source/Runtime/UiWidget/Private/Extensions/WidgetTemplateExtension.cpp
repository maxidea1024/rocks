#include <UiWidget/Extensions/WidgetTemplateExtension.h>

namespace rocks::ui {

Result<ViewModelCreation>
WidgetTemplateExtension::FindViewModelCreation(StringView) const noexcept {
    return Result<ViewModelCreation>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::ui
