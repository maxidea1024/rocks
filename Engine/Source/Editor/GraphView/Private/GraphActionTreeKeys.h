#pragma once

#include <Core/Containers/Array.h>
#include <Input/InputEvent.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class SearchBox;
class TreeView;

} // namespace rocks::ui

namespace rocks::editor {

class GraphActionTree;

// 노드 메뉴와 팔레트가 함께 쓰는 키보드 고르기다(Docs/Design/NodeGraph 11.4.7절 GD-V49 — UE
// SGraphActionMenu::OnKeyDown·SelectNextAction). 분류 칸은 건너뛴다.

// view에서 key 하나만 고르고 보이게 넘긴다(0이면 고름을 비운다). 실패는
// Warning이다.
void SelectGraphActionKey(ui::TreeView& view, uint64 key) noexcept;

// node 아래에서 펼친 분류를 따라 보이는 항목의 키를 위에서부터 out 끝에 더한다. 오류: 할당 실패.
Result<void> CollectVisibleGraphActions(const ui::TreeView& view, const GraphActionTree& actions,
                                        uint64 node, Array<uint64>& out) noexcept;

// 고른 항목을 보이는 다음(step > 0)·앞(step < 0) 항목으로 옮긴다. 끝에서 멈추고, 고른 항목이 없으면
// 처음 보이는 항목을 고른다.
void SelectNextGraphAction(ui::TreeView& view, const GraphActionTree& actions, Allocator& scratch,
                           int32 step) noexcept;

// owner 안의 검색 상자에 초점이 있을 때의 위·아래 키를 처리한다. owner의 OnPreviewKeyChord에서
// 부른다(한 줄 편집기가 위·아래를 초점 이동으로 바꾸기 전에 받는다). 처리했으면 참이다.
bool HandleGraphActionArrowKey(ui::Element& owner, uint32 user, const input::InputEvent& event,
                               ui::KeyChord chord, const ui::SearchBox& search, ui::TreeView& view,
                               const GraphActionTree& actions, Allocator& scratch) noexcept;

} // namespace rocks::editor
