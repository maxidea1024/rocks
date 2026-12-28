#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMembersRowSource.h"

#include "AnimationGraphMemberRow.h"
#include "AnimationGraphMembersSectionRow.h"
#include "AnimationGraphMembersView.h"

namespace rocks::editor {

namespace animation_graph_members_row_source {

// 줄 요소의 종류다. 나무가 종류마다 따로 다시 쓴다.
constexpr uint32 MemberRowKind = 0;
constexpr uint32 SectionRowKind = 1;

template <class Row>
Result<SharedPtr<ui::Element>> MakeRow(Allocator& allocator,
                                       AnimationGraphMembersView& view) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<Row>::TryMake(allocator, allocator, view);
    if (!row) {
        return Made::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Made::Success(row.Value()) : Made::Failure(ready.Error());
}

} // namespace animation_graph_members_row_source

uint32 AnimationGraphMembersRowSource::RootCount() const noexcept {
    return AnimationGraphMemberKindCount;
}

uint64 AnimationGraphMembersRowSource::RootKey(uint32 index) const noexcept {
    return AnimationGraphMembersModel::SectionKey(static_cast<AnimationGraphMemberKind>(index));
}

uint32 AnimationGraphMembersRowSource::ChildCount(uint64 parent) const noexcept {
    return view_.Model().ChildCount(parent);
}

uint64 AnimationGraphMembersRowSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    return view_.Model().ChildKey(parent, index);
}

uint32 AnimationGraphMembersRowSource::RowKind(const ui::TableItem& item) const noexcept {
    using namespace animation_graph_members_row_source;
    return AnimationGraphMembersModel::SectionOf(item.key) ? SectionRowKind : MemberRowKind;
}

Result<SharedPtr<ui::Element>>
AnimationGraphMembersRowSource::CreateRow(Allocator& allocator) noexcept {
    return CreateRowOfKind(animation_graph_members_row_source::MemberRowKind, allocator);
}

Result<SharedPtr<ui::Element>>
AnimationGraphMembersRowSource::CreateRowOfKind(uint32 kind, Allocator& allocator) noexcept {
    using namespace animation_graph_members_row_source;
    return kind == SectionRowKind ? MakeRow<AnimationGraphMembersSectionRow>(allocator, view_)
                                  : MakeRow<AnimationGraphMemberRow>(allocator, view_);
}

Result<void> AnimationGraphMembersRowSource::BindRow(ui::Element& row,
                                                     ui::TableItem item) noexcept {
    if (auto* section = ui::ElementCast<AnimationGraphMembersSectionRow>(&row)) {
        return section->Bind(item);
    }

    return ui::StaticElementCast<AnimationGraphMemberRow>(row).Bind(item);
}

void AnimationGraphMembersRowSource::SetRowSelected(ui::Element& row, ui::TableItem,
                                                    bool selected) noexcept {
    if (auto* member = ui::ElementCast<AnimationGraphMemberRow>(&row)) {
        member->SetSelected(selected);
    }
}

bool AnimationGraphMembersRowSource::IsItemSelectable(ui::TableItem item) const noexcept {
    return !AnimationGraphMembersModel::SectionOf(item.key);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
