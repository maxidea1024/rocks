#pragma once

#include <Base/Types.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <Input/InputEvent.h>

namespace rocks::editor {

// viewport 키 입력이다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.5절). modifiers는 이 키를
// 받은 때의 수정키다.
struct EditorViewportKey {
    input::Key key{};
    // 참이면 누름, 거짓이면 뗌이다.
    bool down = false;
    // 누르고 있어 되풀이된 누름이다.
    bool repeat = false;
    EditorViewportModifiers modifiers{};
    uint32 user = 0;
};

} // namespace rocks::editor
