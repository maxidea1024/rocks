#include "SelectionStep.h"

#include <EditorBackend/Transactions/ObjectRemapTable.h>

namespace rocks::editor::detail {

namespace {

// list의 handle을 table로 바꾸고 ended를 뺀다(순서 유지 — 제자리, 할당 없음). 바꿨거나 뺐는지를
// 돌려준다. 기록된 목록은 reload 앞에 만들어졌고 새 handle은 reload가 만든 객체라(세대가 다르다)
// 목록에 이미 있을 수 없어 겹침을 보지 않는다(지금 선택 SelectionSet::Remap은 reload 사이에 바뀔 수
// 있어 겹침을 본다).
bool RemapSelectionHandles(Array<ObjectHandle>& list, const ObjectRemapTable& table) noexcept {
    bool changed = false;
    usize kept = 0;
    for (usize index = 0; index < list.Size(); ++index) {
        const ObjectHandle mapped = table.Map(list[index]);
        changed = changed || mapped != list[index];
        if (!mapped.IsNull()) {
            list[kept++] = mapped;
        }
    }

    (void)list.TryResize(kept); // 축소는 실패하지 않는다
    return changed;
}

// to를 from으로 바꾼다(실패하면 to는 그대로다).
Result<void> AssignHandles(Array<ObjectHandle>& to, Span<const ObjectHandle> from) noexcept {
    if (auto reserved = to.TryReserve(from.Size()); !reserved) {
        return reserved;
    }

    to.Clear();
    return to.TryAppend(from);
}

} // namespace

SelectionStep::SelectionStep(Allocator& allocator, SelectionSet& selection) noexcept
    : selection_(&selection), before_(allocator), after_(allocator) {
    ++selection_->liveSteps_;
}

SelectionStep::~SelectionStep() {
    if (selection_ != nullptr) {
        --selection_->liveSteps_;
    }
}

bool SelectionStep::DetachFrom(const void* owner) noexcept {
    if (selection_ == nullptr || static_cast<const SelectionSet*>(selection_) != owner) {
        return false;
    }

    // 집합이 이 단계를 합치기 대상으로 기억하면 지운다(집합이 곧 사라지지만 순서와 관계없게).
    if (selection_->lastStep_ == this) {
        selection_->lastStep_ = nullptr;
    }

    --selection_->liveSteps_;
    selection_ = nullptr;
    changed_ = false;
    before_.Reset();
    after_.Reset();
    return true;
}

Result<void> SelectionStep::Init(Span<const ObjectHandle> before,
                                 Span<const ObjectHandle> after) noexcept {
    if (auto copied = AssignHandles(before_, before); !copied) {
        return copied;
    }

    return AssignHandles(after_, after);
}

Result<void> SelectionStep::SetAfter(Span<const ObjectHandle> after) noexcept {
    return AssignHandles(after_, after);
}

Result<bool> SelectionStep::RemapObjects(const ObjectRemapTable& table) noexcept {
    const bool before = RemapSelectionHandles(before_, table);
    const bool after = RemapSelectionHandles(after_, table);
    return Result<bool>::Success(before || after);
}

Result<void> SelectionStep::CheckApply() const noexcept {
    return Result<void>::Success();
}

Result<void> SelectionStep::Apply(bool toRedoSide) noexcept {
    changed_ = false;
    if (selection_ == nullptr || redoSide_ == toRedoSide) {
        return Result<void>::Success();
    }

    auto assigned = selection_->Assign(toRedoSide ? before_.View() : after_.View(),
                                       toRedoSide ? SelectionCause::Undo : SelectionCause::Redo);
    if (!assigned) {
        return Result<void>::Failure(assigned.Error());
    }

    redoSide_ = toRedoSide;
    changed_ = assigned.Value();
    return Result<void>::Success();
}

usize SelectionStep::AppendChanged(Array<ObjectHandle>& revived,
                                   Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_ ? 1 : 0;
}

bool SelectionStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

usize SelectionStep::SnapshotBytes() const noexcept {
    return (before_.Size() + after_.Size()) * sizeof(ObjectHandle);
}

} // namespace rocks::editor::detail
