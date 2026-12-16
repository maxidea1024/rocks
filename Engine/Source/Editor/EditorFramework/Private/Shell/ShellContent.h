#pragma once

#include "ProgressWindowView.h"
#include "ShellLayout.h"
#include "StatusBarProgressArea.h"

#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellPanelIds.h>

#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Drawers/DrawerBar.h>
#include <UiCore/StyleRegistry.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class NotificationList;
class OutputLog;
class Overlay;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class ShellExtensions;

// 셸 내용이다(Docs/Design/RocksStrata 16.3절 4·27장 STD92·28장 STD100·20.10절 STD158·20.11절
// STD164): 위 주 툴바 줄, 주 독 영역(그 위에 서랍 층을 겹친다), 아래 한 줄 상태 표시줄(서랍 단추
// 줄 + 상태 글 + 상태 표시줄 도구 막대 + 진행 영역)을 세로로 쌓고 그 위에 알림 목록을 겹친
// 루트(Overlay).
struct ShellContent {
    // 주 툴바 줄 자리다(비어 있다 — ShellToolBar::Build가 툴바 줄을 넣는다).
    SharedPtr<ui::Overlay> toolBar;
    SharedPtr<ui::DockManager> area;
    // 상태 표시줄 왼쪽 서랍 단추 줄이다(독 영역 칸의 서랍 층에 붙었다 — ShellDrawers가 서랍을
    // 단다).
    SharedPtr<ui::DrawerBar> drawers;
    SharedPtr<ui::Frame> statusBar;
    // 상태 표시줄 글자 레이블이다(self-test가 글자를 그렸는지 본다).
    SharedPtr<ui::TextLabel> statusText;
    // 상태 표시줄 도구 막대 자리다(비어 있다 — ShellStatusBarToolBar::Build가 툴바를 넣는다,
    // ScriptRuntime 32.121절 c2-D6 — UE SStatusBar 메시지·도구 막대·진행 순).
    SharedPtr<ui::Overlay> statusToolBar;
    // 상태 표시줄 진행 영역이다(28장 STD100 — ShellProgress가 갱신한다).
    SharedPtr<StatusBarProgressArea> progress;
    // 진행 창 모양이다(StrataStyle Strata.ProgressWindow.* — 28장 STD102, 셸 진행 소비자가 창을 열
    // 때 쓴다).
    ProgressWindowStyle progressWindowStyle;
    // 주 창 알림 목록이다(27장 STD92 — root Overlay 맨 위, 입력을 받지 않는다).
    SharedPtr<ui::NotificationList> notifications;
    SharedPtr<ui::Element> root;
};

// 셸이 쓰는 모듈 이름(패널 소유자)이다.
inline constexpr StringView ShellModuleName = "EditorFramework";

// 부품 갤러리 패널 ID다(16.3절 4 — 레벨 뷰포트·Output Log ID는 공개 ShellPanelIds.h, 20.12절).
inline constexpr StringView PartsPanelId = "ToolParts";

// 셸 부품이 읽는 스타일이다(Docs/Design/RocksStrata 16.13절). 모두 셸 화면보다 오래 산다.
struct ShellResources {
    const ui::StyleRegistry& styles;
    // StrataStyle 집합이다(styles에 등록된 것).
    const ui::StyleSet& strata;
};

// 주 독 영역·상태 표시줄·알림 목록으로 셸 내용을 만든다. shaper는 알림 글자를 셰이핑한다(셸
// 수명). 오류는 할당·글자 셰이핑 오류, StrataStyle 값이 없으면 NotFound(계약 위반 — Error를
// 남긴다)다.
Result<ShellContent> BuildShellContent(Allocator& allocator, const PanelLabelFactory& makeLabel,
                                       const ShellResources& resources,
                                       SharedPtr<ui::TextShaper> shaper) noexcept;

// 셸 Output Log 패널의 재료와 만든 부품이다(Docs/Design/RocksStrata 21.3절). sink가 없으면 안내
// 패널이다(STD40). view는 마지막으로 만든 부품의 약한 참조다(self-test가 읽는다 — 탭을 닫으면
// 부품이 사라진다).
struct ShellOutputLog {
    SharedPtr<RingLogSink> sink;
    SharedPtr<ui::TextShaper> shaper;
    WeakPtr<ui::OutputLog> view;
};

// 셸 기본 패널 둘을 등록하고 연다(owner는 EditorFramework). Output Log 패널은 log의 고리를 읽는
// OutputLog다(21장). Tool Parts 패널은 extensions의 갤러리 쪽을 보이는 ToolPartsGallery다(29장
// ST6e1). makeLabel·resources·log·extensions는 패널보다 오래 산다.
Result<void> RegisterShellPanels(PanelRegistry& panels, const PanelLabelFactory& makeLabel,
                                 const ShellResources& resources, ShellOutputLog& log,
                                 ShellExtensions& extensions) noexcept;

} // namespace rocks::editor
