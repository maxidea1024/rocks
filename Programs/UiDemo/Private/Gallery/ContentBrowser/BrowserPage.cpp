#include "BrowserPage.h"

#include <UiWindowHost/Text/FontTextShaper.h>

namespace rocks::ui::gallery {

Result<SharedPtr<BrowserView>> BuildContentBrowserPage(GalleryContext& context) noexcept {
    auto shaper =
        SharedPtr<FontTextShaper>::TryMake(context.allocator, context.allocator, context.text);
    if (!shaper) {
        return Result<SharedPtr<BrowserView>>::Failure(shaper.Error());
    }

    auto view = SharedPtr<BrowserView>::TryMake(context.allocator, context.allocator, context,
                                                shaper.Value());
    if (!view) {
        return view;
    }

    auto ready = view.Value()->Initialize();
    return ready ? Move(view) : Result<SharedPtr<BrowserView>>::Failure(ready.Error());
}

} // namespace rocks::ui::gallery
