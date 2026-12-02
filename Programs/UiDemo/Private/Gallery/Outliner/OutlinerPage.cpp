#include "OutlinerPage.h"

#include <UiWindowHost/Text/FontTextShaper.h>

namespace rocks::ui::gallery {

Result<SharedPtr<OutlinerView>> BuildOutlinerPage(GalleryContext& context) noexcept {
    auto shaper =
        SharedPtr<FontTextShaper>::TryMake(context.allocator, context.allocator, context.text);
    if (!shaper) {
        return Result<SharedPtr<OutlinerView>>::Failure(shaper.Error());
    }

    auto view = SharedPtr<OutlinerView>::TryMake(context.allocator, context.allocator, context,
                                                 shaper.Value());
    if (!view) {
        return view;
    }

    auto ready = view.Value()->Initialize();
    return ready ? Move(view) : Result<SharedPtr<OutlinerView>>::Failure(ready.Error());
}

} // namespace rocks::ui::gallery
