#pragma once

#include "GalleryParts.h"

namespace rocks::ui::gallery {

Result<SharedPtr<Element>> BuildContentBrowserPage(GalleryContext& context) noexcept;
}
