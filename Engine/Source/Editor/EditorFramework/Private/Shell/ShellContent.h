#pragma once

#include "../Text/ShellTexts.h"
#include "ShellLayout.h"

#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <PlatformWindow/Window.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Menus/MenuBar.h>
#include <UiCore/StyleRegistry.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

class OutputLog;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class ShellLevels;

// 셸 내용이다(Docs/Design/RocksStrata 16.3절 4): 주 독 영역과 아래 한 줄 상태 표시줄을 세로로 쌓은
// 루트.
struct ShellContent {
    SharedPtr<ui::DockManager> area;
    SharedPtr<ui::Frame> statusBar;
    // 상태 표시줄 글자 레이블이다(self-test가 글자를 그렸는지 본다).
    SharedPtr<ui::TextLabel> statusText;
    SharedPtr<ui::Element> root;
};

// 셸 기본 패널 ID다(16.3절 4 — Log 자리·부품 갤러리 자리).
inline constexpr StringView LogPanelId = "OutputLog";
inline constexpr StringView PartsPanelId = "ToolParts";
// 셸 고정 메뉴 수(File·Edit·Window·Help)다(self-test 검사).
inline constexpr usize ShellMenuCount = 4;

// 셸 부품이 읽는 문자열·스타일이다(Docs/Design/RocksStrata 16.13절). 모두 셸 화면보다 오래 산다.
struct ShellResources {
    const ShellTexts& texts;
    const ui::StyleRegistry& styles;
    // StrataStyle 집합이다(styles에 등록된 것).
    const ui::StyleSet& strata;
};

// 주 독 영역과 상태 표시줄로 셸 내용을 만든다. 오류는 할당·글자 셰이핑 오류, StrataStyle 값이
// 없으면 NotFound(계약 위반 — Error를 남긴다)다.
Result<ShellContent> BuildShellContent(Allocator& allocator, const PanelLabelFactory& makeLabel,
                                       const ShellResources& resources) noexcept;

// 셸 Output Log 패널의 재료와 만든 부품이다(Docs/Design/RocksStrata 21.3절). sink가 없으면 안내
// 패널이다(STD40). view는 마지막으로 만든 부품의 약한 참조다(self-test가 읽는다 — 탭을 닫으면
// 부품이 사라진다).
struct ShellOutputLog {
    SharedPtr<RingLogSink> sink;
    SharedPtr<ui::TextShaper> shaper;
    WeakPtr<ui::OutputLog> view;
};

// 셸 기본 패널 둘을 등록하고 연다(owner는 EditorFramework). Output Log 패널은 log의 고리를 읽는
// OutputLog다(21장). log는 패널보다 오래 산다.
Result<void> RegisterShellPanels(PanelRegistry& panels, const PanelLabelFactory& makeLabel,
                                 const ShellResources& resources, ShellOutputLog& log) noexcept;

// 주 메뉴(File·Edit·Window·Help)다. File은 levels의 Save Current Level·Exit, Edit은 levels의
// Undo·Redo다(Docs/Design/RocksStrata 24.5절 세부 9). Window 메뉴는 panels의 등록 목록(열린 패널은
// 체크 표시 — 누르면 열고 앞으로)과 배치 Save Layout·Reset Layout이다(20.4절 4).
// panels·layout·levels·window는 메뉴보다 오래 산다.
Result<SharedPtr<ui::MenuBar>> BuildShellMenu(Allocator& allocator, ui::Application& app,
                                              platform::Window& window, PanelRegistry& panels,
                                              ShellLayout& layout, const ShellLevels& levels,
                                              const PanelLabelFactory& makeLabel,
                                              const ShellTexts& texts) noexcept;

} // namespace rocks::editor
