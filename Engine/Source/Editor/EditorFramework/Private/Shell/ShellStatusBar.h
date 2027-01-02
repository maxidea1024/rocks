#pragma once

#include "ShellResources.h"
#include "StatusBarProgressArea.h"

#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <ToolElements/Drawers/DrawerStyle.h>

namespace rocks::ui {
class DrawerBar;
class Frame;
class Overlay;
class TextLabel;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

// 서랍 몸체를 겹치는 칸(Overlay)의 층이다: 칸 내용(주 창 독 영역·에셋 편집기 창 내용) 위에 서랍
// 층(Strata 20.10절 STD158 — 서랍 아래 끝 = 상태 표시줄 위 끝). 주 창과 에셋 편집기 창이 같이 쓴다.
inline constexpr int32 ShellDrawerCellContentLayer = 0;
inline constexpr int32 ShellDrawerCellDrawerLayer = 1;

// 상태 표시줄 한 줄의 부품이다(Docs/Design/RocksStrata 28장 STD100·20.10절 STD158, MaterialEditor
// 5.7절 ME1b2b 세부 4 — UE SStatusBar: 서랍 단추·메시지·도구 막대·진행 순).
struct ShellStatusBar {
    // 바탕 Frame이다(StrataStyle 바탕·높이 — 테마를 따른다).
    SharedPtr<ui::Frame> root;
    // 상태 글 레이블이다(self-test가 글자를 그렸는지 본다).
    SharedPtr<ui::TextLabel> statusText;
    // 상태 표시줄 도구 막대 자리다(비어 있다 — 부르는 쪽이 툴바를 넣는다).
    SharedPtr<ui::Overlay> toolBar;
    // 진행 영역이다(셸 진행 소비자가 갱신한다).
    SharedPtr<StatusBarProgressArea> progress;
};

// 상태 표시줄 서랍 줄의 모양이다(기본 서랍 모양 + StrataStyle 구획 바탕·여백 —
// Docs/Design/RocksStrata 44.4.3 1). 주 창과 에셋 편집기 창의 DrawerBar가 같이 쓴다. 오류:
// StrataStyle 값이 없으면 NotFound(Error를 남긴다).
Result<ui::DrawerStyle> MakeShellDrawerStyle(const ShellResources& resources) noexcept;

// 상태 표시줄 한 줄을 짓는다: [서랍 단추 줄][상태 글(남는 폭, 처음에는 비었다 — UE)][도구 막대
// 자리][진행 영역]. 높이는 StatusBarHeight이고 부품마다 구획(BarSection)이 두른다 — 빈 구획은
// 접힌다. drawers가 null이면 서랍 단추 줄 칸이 없다(에셋 편집기 창 — ME1b3까지). shaper는 진행 영역
// 글자를 셰이핑한다. 오류: StrataStyle 값이 없으면 NotFound(Error를 남긴다), 할당·레이블 오류.
Result<ShellStatusBar> BuildShellStatusBar(Allocator& allocator, const PanelLabelFactory& makeLabel,
                                           const ShellResources& resources,
                                           const SharedPtr<ui::TextShaper>& shaper,
                                           const SharedPtr<ui::DrawerBar>& drawers) noexcept;

// 상태 글을 바꾼다. 빈 글이면 비운다. 오류: 지은 상태 표시줄이 아님 NotReady, 레이블의 오류.
Result<void> ShowShellStatusText(const ShellStatusBar& bar, const Text& text,
                                 const SharedPtr<ui::TextShaper>& shaper) noexcept;

} // namespace rocks::editor
