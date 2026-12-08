#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Asset Browser 동작 종류다(Docs/Design/RocksStrata 22.5절 ST8a5b — 오류 문구의 {Action}).
enum class AssetBrowserActionKind : uint8 {
    Rename,
    Duplicate,
    Delete,
    Undo,
    Redo,
    Move
};

} // namespace rocks::editor
