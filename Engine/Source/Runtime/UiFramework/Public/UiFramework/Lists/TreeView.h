#pragma once

#include <Core/Containers/HashSet.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::ui {

// 트리 목록이다(펼친 마디만 전위 순서로 보인다). 왼쪽·오른쪽 키가 펼침과 부모·첫 자식 이동이다
// (UE STreeView::OnKeyDown — Docs/Design/UiToolkit 26.10절): 오른쪽은 자식이 있으면 접혀 있을 때
// 펼치고 펼쳐져 있으면 첫 자식으로, 왼쪽은 펼쳐져 있으면 접고 아니면 부모로 간다. Shift와 함께면
// 그 마디와 모든 자손을 펼치거나 접는다. Alt가 눌려 있으면 처리하지 않는다.
class ROCKS_UIFRAMEWORK_API TreeView final : public ListView {
    ROCKS_UI_ELEMENT(TreeView, ListView)

public:
    TreeView(Allocator& allocator, TableRowSource& source) noexcept;
    TreeView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept;
    Result<void> SetExpanded(uint64 key, bool expanded) noexcept;
    // 자식이 있는 모든 마디를 펼친다(이미 펼친 것은 그대로 — 지금 보이지 않는 마디의 펼침도
    // 남는다).
    Result<void> ExpandAll() noexcept;
    void CollapseAll() noexcept;
    // 펼침이 바뀐 키마다 부른다(UE STreeView OnExpansionChanged — 펼침 저장). SetExpanded·
    // SetExpandedRecursive·ExpandAll·CollapseAll·키보드 왼쪽·오른쪽·펼침 화살표 모두 이 하나로
    // 온다. 바뀌지 않은 키는 부르지 않는다. 콜백 안에서 펼침을 바꿔도 된다(다시 알린다).
    //
    // 사용 예:
    //   tree->SetOnExpansionChanged(Delegate<void(uint64, bool)>::CreateLambda(
    //       [&settings](uint64 key, bool expanded) noexcept { settings.Save(key, expanded); }));
    void SetOnExpansionChanged(Delegate<void(uint64, bool)>&& callback) noexcept;
    bool IsExpanded(uint64 key) const noexcept;
    // key와 그 모든 자손을 펼치거나 접는다(UE 펼침 화살표 Shift 누름 — Shift+오른쪽·왼쪽). 할당
    // 실패는 그 오류이고 그때까지 바꾼 것은 남는다. 순환 키는 한 번만 본다.
    Result<void> SetExpandedRecursive(uint64 key, bool expanded) noexcept;
    // 고른 항목의 조상 행을 TableRowStyle::highlighted로 칠한다(UE
    // HighlightParentNodesForSelection, 기본 거짓). 접혀 보이지 않는 항목의 조상은 원본이
    // TableRowSource::AppendSelectionAncestors로 알려 준다.
    //
    // 사용 예: tree.SetHighlightsSelectionAncestors(true);
    void SetHighlightsSelectionAncestors(bool highlights) noexcept;
    // 원본이 아는 선택이 바뀌었는데 이 트리의 선택은 그대로일 때 조상 강조를 다시 맞춘다.
    void RefreshSelectionAncestors() noexcept;
    NavigationBoundary OnNavigation(uint32 user, FocusDirection direction) noexcept override;
    void Refresh() noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    // 목록이 채우는 것에 깊이, 형제 중 순서, 펼침 상태와 Expand·Collapse를 더한다. 행이 역할을
    // 정하지 않았으면 TreeItem이다.
    void DescribeAccessibleChild(const Element& child,
                                 AccessibleItem& item) const noexcept override;
    bool PerformAccessibleChildAction(Element& child, AccessibleAction action,
                                      const AccessibleArgument& argument) noexcept override;
    // 펼친 행 목록을 다시 만들고(원본 계층이 바뀌었을 수 있다) 붙은 행은 키로 남긴다.
    void RefreshItems() noexcept override;

protected:
    Result<void> PrepareItems() noexcept override;
    uint32 ItemCount() const noexcept override;
    TableItem ItemAt(uint32 index) const noexcept override;
    Optional<uint32> LocateItem(uint64 key) const noexcept override;
    // 자식이 있는 행은 펼침을 뒤집는다(UE STableRow::OnMouseButtonDoubleClick).
    void OnItemDoubleClicked(const TableItem& item) noexcept override;
    void OnSelectionUpdated() noexcept override;
    bool IsItemHighlighted(uint64 key) const noexcept override;

private:
    Result<void> RebuildHierarchy(bool expandAll) noexcept;
    // RebuildHierarchy 본문이다(원본의 Begin·EndHierarchy 사이에서 visible_을 만든다).
    Result<void> RebuildVisible(bool expandAll) noexcept;
    // 키보드 자리 항목에 왼쪽·오른쪽을 적용한다. 자리가 없으면 거짓(목록 기본 처리)이다.
    bool ApplyExpansionKey(uint32 user, bool right) noexcept;
    // 바뀐 키들을 알린다(알림 중 펼침이 바뀌어도 이 목록은 그대로다).
    void NotifyExpansion(Span<const uint64> keys, bool expanded) noexcept;
    // ancestors_를 보이는 행과 원본에서 다시 모은다.
    Result<void> CollectSelectionAncestors() noexcept;
    HashSet<uint64> expanded_;
    // 강조할 조상 행의 키다(SetHighlightsSelectionAncestors가 참일 때만 채운다).
    HashSet<uint64> ancestors_;
    bool highlightsAncestors_ = false;
    Delegate<void(uint64, bool)> expansionChanged_;
    Array<TableItem> visible_;
    // visible_과 나란한 형제 중 순서(1부터)와 형제 수다.
    struct SiblingPlace {
        uint32 position = 0;
        uint32 count = 0;
    };
    Array<SiblingPlace> places_;
    bool hierarchyDirty_ = true;
    bool expandAllPending_ = false;
};

} // namespace rocks::ui
