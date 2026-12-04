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
    virtual Result<void> BindRow(Element& row, TableItem item) noexcept = 0;
    // 모델은 이 알림에서 행의 선택 표시를 갱신한다. 재사용한 행도 새 항목의 상태를 전달받는다.
    virtual void SetRowSelected(Element& row, TableItem item, bool selected) noexcept;
    virtual void ReleaseRow(Element& row, TableItem item) noexcept;
};

} // namespace rocks::ui
