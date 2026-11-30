#pragma once

#include "GalleryParts.h"

namespace rocks::ui::gallery {

// A dockable scene hierarchy backed by the framework's virtualized TreeView.
Result<SharedPtr<Element>> BuildOutlinerPage(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
