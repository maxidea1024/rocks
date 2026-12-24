#include "ShellPanelWindows.h"

#include "EditorWindowSize.h"

#include <EditorFramework/Panels/PanelRegistry.h>

namespace rocks::editor {

// 독 창 제어는 주 창 영역도 본다 — 등록부가 주 독 영역을 먼저 보므로 여기서는 떠 있는 창만 남는다.
Result<bool> ShellPanelWindows::RevealInWindow(StringView id) noexcept {
    return docks_.RevealTab(id);
}

Result<void> ShellPanelWindows::OpenInNewWindow(StringView id, Vec2 size) noexcept {
    const Vec2 content =
        size == PanelEditorWindowSize ? EditorWindowSize(primary_.NativeWindow()) : size;
    return docks_.OpenTabInNewWindow(primary_, id, content);
}

bool ShellPanelWindows::IsOpenInWindow(StringView id) const noexcept {
    return docks_.IsTabOpen(id);
}

Result<bool> ShellPanelWindows::CloseInWindow(StringView id) noexcept {
    return docks_.CloseTab(id);
}

Result<bool> ShellPanelWindows::DrawAttention(StringView id) noexcept {
    return docks_.DrawAttention(id);
}

} // namespace rocks::editor
