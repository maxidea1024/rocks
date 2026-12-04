#pragma once

#include <EditorFramework/Panels/PanelRegistry.h>
#include <PlatformWindow/Window.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Menus/MenuBar.h>
#include <UiFramework/Application/Application.h>

namespace rocks::editor {

// 셸 내용이다(Docs/Design/RocksStrata 16.3절 4): 주 독 영역과 아래 한 줄 상태 표시줄을 세로로 쌓은
// 루트.
struct ShellContent {
    SharedPtr<ui::DockManager> area;
    SharedPtr<ui::Element> statusBar;
    SharedPtr<ui::Element> root;
};

// 셸 기본 패널 ID다(16.3절 4 — Log 자리·부품 갤러리 자리).
inline constexpr StringView LogPanelId = "OutputLog";
inline constexpr StringView PartsPanelId = "ToolParts";
// 셸 고정 메뉴 수(File·Edit·Window·Help)다(self-test 검사).
inline constexpr usize ShellMenuCount = 4;

// 주 독 영역과 상태 표시줄로 셸 내용을 만든다. 오류는 할당·글자 셰이핑 오류다.
Result<ShellContent> BuildShellContent(Allocator& allocator,
                                       const PanelLabelFactory& makeLabel) noexcept;

// 셸 기본 패널 둘을 등록하고 연다(owner는 EditorFramework).
Result<void> RegisterShellPanels(PanelRegistry& panels,
                                 const PanelLabelFactory& makeLabel) noexcept;

// 주 메뉴(File·Edit·Window·Help — Edit은 Transaction 연결 전이라 비활성)다. Window 메뉴는 panels의
// 등록 목록으로 패널을 연다. panels·window는 메뉴보다 오래 산다.
Result<SharedPtr<ui::MenuBar>> BuildShellMenu(Allocator& allocator, ui::Application& app,
                                              platform::Window& window, PanelRegistry& panels,
                                              const PanelLabelFactory& makeLabel) noexcept;

} // namespace rocks::editor
