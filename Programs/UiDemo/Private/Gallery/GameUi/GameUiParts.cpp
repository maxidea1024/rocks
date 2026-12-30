#include "GameUiParts.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Layout/Frame.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

namespace rocks::ui::gallery {

void WarnGameUiFailure(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogUiDemo, "The Game UI tab could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

Result<RootRef<Widget>> MakeGameUiLabelRoot(GalleryWidgetHost& host, StringView name,
                                            const Text& text) noexcept {
    auto label = host.ConstructRoot(GeneratedType<TextLabelWidget>::Id(), name);
    if (!label) {
        return label;
    }

    auto set = host.Edit<TextLabelWidget>(
        label.Value().Handle(),
        [&text](TextLabelWidget& widget) noexcept { return widget.SetText(text); });
    if (!set) {
        return Result<RootRef<Widget>>::Failure(set.Error());
    }

    return label;
}

Result<ObjectHandle> MakeGameUiLabel(GalleryWidgetHost& host, StringView name,
                                     const Text& text) noexcept {
    auto label = host.Construct(GeneratedType<TextLabelWidget>::Id(), name);
    if (!label) {
        return label;
    }

    auto set = host.Edit<TextLabelWidget>(
        label.Value(), [&text](TextLabelWidget& widget) noexcept { return widget.SetText(text); });
    if (!set) {
        return Result<ObjectHandle>::Failure(set.Error());
    }

    return label;
}

Result<SharedPtr<Element>> MakeGameUiPanel(GalleryContext& context,
                                           const SharedPtr<Element>& content, Vec2 size) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(context.allocator, context.allocator);
    if (!frame) {
        return Result<SharedPtr<Element>>::Failure(frame.Error());
    }

    auto built = frame.Value()->Construct({.content = content, .desiredSize = size});
    if (built) {
        built = frame.Value()->SetStyleBrush(StyleBrush::Color(ThemeSlot::Recessed));
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(frame.Value());
}

} // namespace rocks::ui::gallery
