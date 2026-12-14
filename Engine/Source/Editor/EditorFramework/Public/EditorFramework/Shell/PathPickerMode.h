#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 경로 선택기 방식이다(Docs/Design/RocksStrata 38장 세부 5 — UE SDlgPickPath는 폴더만,
// SDlgPickAssetPath는 폴더와 새 에셋 이름을 받는다).
enum class PathPickerMode : uint8 {
    Folder,
    AssetName
};

} // namespace rocks::editor
