#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 에셋 선택기 보기 방식이다(Docs/Design/RocksStrata 33.13절 3 — UE EAssetViewType Tile·List).
enum class AssetPickerViewMode : uint8 {
    Tile,
    List
};

} // namespace rocks::editor
