#pragma once

#include <EditorFramework/Panels/PanelWindowHost.h>

#include <ToolElements/Docking/DockWindowController.h>
#include <UiWindowHost/Window/UiWindow.h>

namespace rocks::editor {

// 셸의 패널 창 자리다(Docs/Design/RocksStrata 20.12절 5): 독 창 제어로 떠 있는 창의 패널을 앞으로
// 내고 닫고, 배치에 자리가 없는 패널을 주 창 기준 새 창에 연다(UE FTabManager::InvokeTab의 새 창).
// docks·primary는 이 자리보다 오래 산다. UI 스레드 전용이다.
class ShellPanelWindows final : public PanelWindowHost {
public:
    ShellPanelWindows(ui::DockWindowController& docks, ui::UiWindow& primary) noexcept
        : docks_(docks), primary_(primary) {
    }

    Result<bool> RevealInWindow(StringView id) noexcept override;
    Result<void> OpenInNewWindow(StringView id, Vec2 size) noexcept override;
    bool IsOpenInWindow(StringView id) const noexcept override;
    Result<bool> CloseInWindow(StringView id) noexcept override;
    Result<bool> DrawAttention(StringView id) noexcept override;

private:
    ui::DockWindowController& docks_;
    ui::UiWindow& primary_;
};

} // namespace rocks::editor
