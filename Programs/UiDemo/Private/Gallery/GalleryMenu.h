#pragma once

#include "GalleryParts.h"

#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::ui::gallery {

ElementChild GalleryIcon(VectorImageKey key, float size,
                         ThemeSlot tint = ThemeSlot::Foreground) noexcept;
Result<SharedRef<MenuAnchor>> GalleryMenu(GalleryContext& context, ElementChild content,
                                          StringView accessibleName, MenuFill&& fill) noexcept;

} // namespace rocks::ui::gallery
