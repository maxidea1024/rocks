#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 편집 모드에 먼저 묻는 편집 명령이다(Docs/Design/RocksStrata/51-EditorModes.ko.md STD336 — UE
// EEditAction을 묻는 다섯 명령).
enum class EditorModeEdit : uint8 {
    Delete,
    Cut,
    Copy,
    Paste,
    Duplicate
};

} // namespace rocks::editor
