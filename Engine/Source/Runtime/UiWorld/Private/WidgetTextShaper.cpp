#include "WidgetTextShaper.h"

#include <Object/ObjectRegistry.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Core/WidgetTree.h>

namespace rocks::ui {

Result<void> ProvideTextShaper(ObjectRegistry& objects, UserWidget& widget,
                               const SharedPtr<TextShaper>& shaper) noexcept {
    if (!shaper) {
        return Result<void>::Success();
    }

    if (auto ready = widget.Initialize(objects); !ready) {
        return ready;
    }

    auto tree = objects.ResolveForWrite<WidgetTree>(objects.OwnerAccess(), widget.Tree());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    WidgetTree& widgets = *tree.Value().Get().Value();
    if (!widgets.GetTextShaper()) {
        widgets.SetTextShaper(shaper);
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
