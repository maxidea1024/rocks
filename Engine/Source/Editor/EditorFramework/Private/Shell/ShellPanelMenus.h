#pragma once

#include <EditorFramework/Panels/PanelMenuPlace.h>

#include <Core/Result.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class PanelRegistry;

// place에 놓인 패널의 항목을 이름순으로 더한다. 열린 패널에는 체크 표시가 있고, 누르면 열어 앞으로
// 가져온다. LevelEditor 자리는 Inspector 하위 메뉴를 먼저 두고 그 뒤에 패널을 둔다(UE
// FWorkspaceItemSort — 묶음이 먼저다). panels는 메뉴보다 오래 산다.
Result<void> AddPanelMenuEntries(ui::MenuBuilder& menu, PanelRegistry& panels,
                                 PanelMenuPlace place) noexcept;

} // namespace rocks::editor
