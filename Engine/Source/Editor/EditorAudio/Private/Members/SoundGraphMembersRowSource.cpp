#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphMembersRowSource.h"

#include "SoundGraphMemberRow.h"
#include "SoundGraphMembersSectionRow.h"
#include "SoundGraphMembersView.h"

namespace rocks::editor {

namespace {

// 줄 요소의 종류다(트리가 종류마다 따로 다시 쓴다).
constexpr uint32 MemberRowKind = 0;
constexpr uint32 SectionRowKind = 1;

template <class Row>
Result<SharedPtr<ui::Element>> MakeRow(Allocator& allocator, SoundGraphMembersView& view) noexcept {
    auto row = SharedPtr<Row>::TryMake(allocator, allocator, view);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

} // namespace

uint32 SoundGraphMembersRowSource::RootCount() const noexcept {
    return soundgraph::SoundGraphMemberKindCount;
}

uint64 SoundGraphMembersRowSource::RootKey(uint32 index) const noexcept {
    return SoundGraphMembersModel::SectionKey(static_cast<soundgraph::SoundGraphMemberKind>(index));
}

uint32 SoundGraphMembersRowSource::ChildCount(uint64 parent) const noexcept {
    const auto section = SoundGraphMembersModel::SectionOf(parent);
    return section ? view_.Model().Count(*section) : 0;
}

uint64 SoundGraphMembersRowSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    const auto section = SoundGraphMembersModel::SectionOf(parent);
    return section ? view_.Model().KeyAt(*section, index) : NoSoundGraphMemberKey;
}

uint32 SoundGraphMembersRowSource::RowKind(const ui::TableItem& item) const noexcept {
    return SoundGraphMembersModel::SectionOf(item.key) ? SectionRowKind : MemberRowKind;
}

Result<SharedPtr<ui::Element>>
SoundGraphMembersRowSource::CreateRow(Allocator& allocator) noexcept {
    return CreateRowOfKind(MemberRowKind, allocator);
}

Result<SharedPtr<ui::Element>>
SoundGraphMembersRowSource::CreateRowOfKind(uint32 kind, Allocator& allocator) noexcept {
    return kind == SectionRowKind ? MakeRow<SoundGraphMembersSectionRow>(allocator, view_)
                                  : MakeRow<SoundGraphMemberRow>(allocator, view_);
}

Result<void> SoundGraphMembersRowSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    if (auto* section = ui::ElementCast<SoundGraphMembersSectionRow>(&row)) {
        return section->Bind(item);
    }

    return ui::StaticElementCast<SoundGraphMemberRow>(row).Bind(item);
}

void SoundGraphMembersRowSource::SetRowSelected(ui::Element& row, ui::TableItem,
                                                bool selected) noexcept {
    if (auto* member = ui::ElementCast<SoundGraphMemberRow>(&row)) {
        member->SetSelected(selected);
    }
}

bool SoundGraphMembersRowSource::IsItemSelectable(ui::TableItem item) const noexcept {
    return !SoundGraphMembersModel::SectionOf(item.key);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
