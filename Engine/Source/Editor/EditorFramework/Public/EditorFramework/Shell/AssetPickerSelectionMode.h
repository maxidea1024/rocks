#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 에셋 선택기 고르기 방식이다(Docs/Design/RocksStrata 33.13절 3 — UE ESelectionMode Single·Multi).
enum class AssetPickerSelectionMode : uint8 {
    Single,
    Multi
};

} // namespace rocks::editor
