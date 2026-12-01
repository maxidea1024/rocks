#pragma once

#include <Base/Types.h>

namespace rocks::ui::gallery {

// 자산 보기 방식이다(Docs/Design/UiToolkit 26.12절 — UE EAssetViewType Tile·List).
enum class BrowserViewMode : uint8 {
    Tiles,
    List
};

} // namespace rocks::ui::gallery
