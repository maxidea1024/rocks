#include <UiWidget/Extensions/WidgetAssetExtension.h>
#include <UiWidget/Extensions/WidgetAssetExtension.generated.h>

namespace rocks::ui {

WidgetAssetExtension::WidgetAssetExtension(Allocator&) noexcept {
}

Result<SharedPtr<const WidgetTemplateExtension>>
WidgetAssetExtension::Compile(const WidgetExtensionCompileContext&,
                              Span<const ObjectHandle>) const noexcept {
    return Result<SharedPtr<const WidgetTemplateExtension>>::Success({});
}

} // namespace rocks::ui
