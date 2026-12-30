#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 편집 명령에 대한 모드의 답이다(Docs/Design/RocksStrata/51-EditorModes.ko.md STD336 — UE
// EEditAction).
enum class EditorModeEditState : uint8 {
    // 모드가 관여하지 않는다. 편집기의 원래 동작을 한다.
    Skip,
    // 모드가 처리한다(EditorMode::RunEditCommand).
    Process,
    // 이 명령을 끈다.
    Halt
};

} // namespace rocks::editor
