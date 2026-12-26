#include "ShellPanelWindows.h"

#include "EditorWindowSize.h"

#include <EditorFramework/Panels/PanelRegistry.h>

namespace rocks::editor {

// 독 창 제어는 주 창 영역도 본다 — 등록부가 주 독 영역을 먼저 보므로 여기서는 떠 있는 창만 남는다.
// 탭 여럿을 띄운 창에서 하나만 닫으면 등록이 그 창에 남는다 — 그 창에 되살린다.
Result<bool> ShellPanelWindows::RevealInWindow(StringView id) noexcept {
    auto revealed = docks_.RevealTab(primary_, id);
    return revealed && !revealed.Value() ? docks_.RestoreFloatingTab(primary_, id) : Move(revealed);
}

Result<void> ShellPanelWindows::OpenInNewWindow(StringView id, Vec2 size) noexcept {
    const Vec2 content =
        size == PanelEditorWindowSize ? EditorWindowSize(primary_.NativeWindow()) : size;
    return docks_.OpenTabInNewWindow(primary_, id, content);
}

bool ShellPanelWindows::IsOpenInWindow(StringView id) const noexcept {
    return docks_.IsTabOpen(primary_, id);
}

Result<bool> ShellPanelWindows::CloseInWindow(StringView id) noexcept {
    return docks_.CloseTab(primary_, id);
}

Result<bool> ShellPanelWindows::DrawAttention(StringView id) noexcept {
    return docks_.DrawAttention(primary_, id);
}

} // namespace rocks::editor
