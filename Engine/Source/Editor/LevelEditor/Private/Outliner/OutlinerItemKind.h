#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Outliner 모델 항목의 종류다. World 줄은 항목이 아니다(OutlinerWorldItemKey).
enum class OutlinerItemKind : uint8 {
    Actor,
    // Actor 폴더다(Docs/Design/RocksStrata 46장 — UE FActorFolderTreeItem).
    Folder
};

} // namespace rocks::editor
