#pragma once

#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::ui {
class UiWindowSet;
} // namespace rocks::ui

namespace rocks::editor {

class ElementTreeView;

// Element Tree 패널 ID다(Docs/Design/RocksStrata 28장 STD105 — Window 메뉴, 기본 배치에는 없다).
inline constexpr StringView ElementTreePanelId = "ElementTree";

// 셸 Element Tree의 만든 부품이다(28.5절 7). view는 마지막으로 만든 본체의 약한 참조(self-test가
// 읽는다 — 탭을 닫으면 본체가 사라진다), commands는 Open Element Tree를 매핑한 창 단위 명령
// 목록이다(주 창 Application과 메뉴 막대가 쥔다).
struct ShellElementTree {
    WeakPtr<ElementTreeView> view;
    SharedPtr<ui::CommandList> commands;
};

// Element Tree 패널을 등록한다(owner는 EditorFramework, 열지 않는다). 내용은 windows의 창을 보는
// ElementTreeView다. windows·tree는 등록부보다 오래 산다. 오류는 등록부 오류다(Error 로그).
Result<void> RegisterShellElementTree(PanelRegistry& panels, ui::UiWindowSet& windows,
                                      ShellElementTree& tree) noexcept;

// Open Element Tree 명령을 매핑한 창 단위 목록을 tree.commands에 만든다(Strata.MainFrame 셋 —
// 실행은 panels.Open, 실패 Warning). panels는 목록보다 오래 산다. 오류: 할당·매핑 오류.
Result<void> MakeElementTreeCommands(Allocator& allocator, const ui::CommandSet& mainFrame,
                                     const ui::BindingManager& bindings, PanelRegistry& panels,
                                     ShellElementTree& tree) noexcept;

} // namespace rocks::editor
