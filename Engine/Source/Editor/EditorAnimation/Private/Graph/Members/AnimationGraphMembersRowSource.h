#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class AnimationGraphMembersView;

// Members 나무의 줄 공급자다. 뿌리는 묶음 줄 넷이고 그 아래가 멤버 줄이다. 보기가 쥐고 나무보다
// 오래 산다.
class AnimationGraphMembersRowSource final : public ui::TableRowSource {
public:
    explicit AnimationGraphMembersRowSource(AnimationGraphMembersView& view) noexcept
        : view_(view) {
    }

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    uint32 RowKind(const ui::TableItem& item) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<SharedPtr<ui::Element>> CreateRowOfKind(uint32 kind,
                                                   Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;
    bool IsItemSelectable(ui::TableItem item) const noexcept override;

private:
    AnimationGraphMembersView& view_;
};

} // namespace rocks::editor
