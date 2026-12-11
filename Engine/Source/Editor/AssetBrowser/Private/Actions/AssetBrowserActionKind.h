#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Asset Browser 동작 종류다(Docs/Design/RocksStrata 22.5절 ST8a5b — 오류 문구의 {Action}, Import·
// Reimport는 23장 ST8c3, CreateLevel은 24장 ST9a2b, CreateFolder는 33장 ST8d4b).
enum class AssetBrowserActionKind : uint8 {
    Rename,
    Duplicate,
    Delete,
    Undo,
    Redo,
    Move,
    Import,
    Reimport,
    // 빈 레벨 만들기(24장 STD68 — "New Level").
    CreateLevel,
    // 빈 폴더 만들기(33.12절 4 — "New Folder").
    CreateFolder
};

} // namespace rocks::editor
