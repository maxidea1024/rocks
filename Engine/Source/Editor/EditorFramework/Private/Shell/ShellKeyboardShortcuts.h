#pragma once

#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {
class CommandList;
}

namespace rocks::editor {

class EditorCommands;
class KeyboardShortcutsView;

// Keyboard Shortcuts 패널 ID다(26장 STD90 — Window 메뉴, 기본 배치에는 없다).
inline constexpr StringView KeyboardShortcutsPanelId = "KeyboardShortcuts";

// 셸 Keyboard Shortcuts 패널의 만든 부품이다. view는 마지막으로 만든 본체의 약한 참조다(self-test가
// 읽는다 — 탭을 닫으면 본체가 사라진다, Output Log와 같다).
struct ShellKeyboardShortcuts {
    WeakPtr<KeyboardShortcutsView> view;
};

// Keyboard Shortcuts 패널을 등록한다(owner는 EditorFramework, 열지 않는다 — 26.5절 6). 내용은
// commands의 셋 전부로 지은 KeyboardShortcutsView다. commands·shortcuts는 등록부보다 오래 산다.
// 오류는 등록부 오류다(Error 로그).
Result<void> RegisterShellKeyboardShortcuts(PanelRegistry& panels, EditorCommands& commands,
                                            ShellKeyboardShortcuts& shortcuts) noexcept;

// Edit › Configuration의 Keyboard Shortcuts...(Ctrl+Alt+K)가 패널을 열게 창 명령 목록에 얹는다(UE
// FGlobalEditorCommonCommands::OpenKeyboardShortcuts). panels는 얹은 동안 살아 있다.
Result<void> MapKeyboardShortcutsCommand(ui::CommandList& commands, PanelRegistry& panels) noexcept;

} // namespace rocks::editor
