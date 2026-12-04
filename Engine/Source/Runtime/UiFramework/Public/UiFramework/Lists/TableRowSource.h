#pragma once

#include <UiCore/Element.h>

namespace rocks::ui {

// 선(wire) bit를 담는 깊이 수다(Docs/Design/UiToolkit 31.6절 — 넘는 깊이는 선 없음).
inline constexpr uint32 MaxTableWireDepth = 64;

// 목록 항목이다. 트리(TreeView)는 깊이·자식 있음·펼침·마지막 자식·선 bit를 채운다(UE ITableRow의
// DoesItemHaveChildren·IsItemExpanded·IsLastChild·GetWiresNeededByDepth — 펼침 화살표가 쓴다).
// 평평한 목록은 key와 depth 0만 쓴다. wires의 bit L은 깊이 L의 조상(L == depth면 자기 자신)에게 뒤
// 형제가 있다는 뜻이다.
struct TableItem {
    uint64 key = 0;
    uint32 depth = 0;
    bool hasChildren = false;
    bool expanded = false;
    bool lastChild = false;
    uint64 wires = 0;
    // 스크롤·가상화와 무관한 목록 번호다(목록은 항목 순서, 트리는 펼쳐진 행 순서 — 줄무늬·키보드
    // 이동 같은 행 번호 규칙에 쓴다).
    uint32 listIndex = 0;
};

// 키는 모델 안에서 유일해야 한다. 원본이 바뀌면 뷰의 Refresh를 호출한다.
class ROCKS_UIFRAMEWORK_API TableRowSource {
public:
    virtual ~TableRowSource() noexcept = default;
    virtual uint32 RootCount() const noexcept = 0;
    virtual uint64 RootKey(uint32 index) const noexcept = 0;
    virtual uint32 ChildCount(uint64 parent) const noexcept;
    virtual uint64 ChildKey(uint64 parent, uint32 index) const noexcept;
    virtual Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept = 0;
    // 행 종류다(Docs/Design/UiToolkit 35.2절 — 범주·속성·배열 행처럼 서로 다른 Element). 목록은
    // 종류마다 반납 행을 따로 모아 같은 종류에만 다시 쓴다. 기본은 모두 종류 0이다.
    virtual uint32 RowKind(const TableItem& item) const noexcept;
    // kind 종류의 새 행을 만든다. 기본은 CreateRow(allocator)다(종류를 쓰는 원본이 재정의한다).
    virtual Result<SharedPtr<Element>> CreateRowOfKind(uint32 kind, Allocator& allocator) noexcept;
    virtual Result<void> BindRow(Element& row, TableItem item) noexcept = 0;
    // 모델은 이 알림에서 행의 선택 표시를 갱신한다. 재사용한 행도 새 항목의 상태를 전달받는다.
    virtual void SetRowSelected(Element& row, TableItem item, bool selected) noexcept;
    virtual void ReleaseRow(Element& row, TableItem item) noexcept;
};

} // namespace rocks::ui
