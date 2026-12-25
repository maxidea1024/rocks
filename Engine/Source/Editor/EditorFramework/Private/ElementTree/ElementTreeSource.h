#pragma once

#include "ElementTreeEntry.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class ElementTreeView;

// 한 번에 뜨는 행 수의 상한이다(28.5절 7 — 무한 트리 방지, 넘으면 자르고 Warning).
inline constexpr uint32 ElementTreeMaxRows = 100000;
// 키가 가리키는 행이 없다는 표지다.
inline constexpr usize ElementTreeNoEntry = NumericLimits<usize>::Max();

// Element Tree의 행 공급이다(28.5절 7). Capture가 루트부터 깊이 우선 전위로 소유 자식 전부(UE
// AllChildren)를 평평한 행으로 뜬다 — 재귀 없이 명시 stack이다. 키는 행 번호 + 1이고, 트리 자식은
// 행마다 자식 행 번호 목록이다. 행 Element는 ElementTreeRow다(본체의 열 머리를 따른다). UI
// 스레드에서만 쓴다.
//
// 사용 예:
//   ElementTreeSource source(allocator, view);
//   if (source.Capture(window.App().GetRoot())) { tree.Refresh(); }
class ElementTreeSource final : public ui::TableRowSource {
public:
    ElementTreeSource(Allocator& allocator, ElementTreeView& view) noexcept;

    // root부터 다시 뜬다(앞 행은 버린다). root가 비면 행이 없다. 상한을 넘으면 그 뒤를 버리고
    // Warning이다(성공). 오류: 할당 실패(행이 없는 채로 남는다).
    Result<void> Capture(const SharedPtr<ui::Element>& root) noexcept;
    void Clear() noexcept;

    usize EntryCount() const noexcept {
        return entries_.Size();
    }

    const ElementTreeEntry& Entry(usize index) const noexcept {
        return entries_[index];
    }

    // 마지막 Capture가 상한으로 잘렸는지다.
    bool Truncated() const noexcept {
        return truncated_;
    }

    static uint64 KeyOf(usize index) noexcept {
        return static_cast<uint64>(index) + 1;
    }

    // key의 행 번호다(없으면 ElementTreeNoEntry).
    usize IndexOf(uint64 key) const noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    // 자식 목록(childStart_·children_)을 만든다.
    Result<void> BuildChildLists() noexcept;

    ElementTreeView& view_;
    Array<ElementTreeEntry> entries_;
    // 행마다 children_ 안 첫 자식 자리다.
    Array<uint32> childStart_;
    // 부모 순서로 모은 자식 행 번호다.
    Array<uint32> children_;
    bool truncated_ = false;
};

} // namespace rocks::editor
