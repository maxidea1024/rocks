#include "SelectionStep.h"

namespace rocks::editor::detail {

namespace {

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
    : selection_(selection), before_(allocator), after_(allocator) {
    ++selection_.liveSteps_;
}

SelectionStep::~SelectionStep() {
    --selection_.liveSteps_;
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

Result<void> SelectionStep::CheckApply() const noexcept {
    return Result<void>::Success();
}

Result<void> SelectionStep::Apply(bool toRedoSide) noexcept {
    changed_ = false;
    if (redoSide_ == toRedoSide) {
        return Result<void>::Success();
    }

    auto assigned = selection_.Assign(toRedoSide ? before_.View() : after_.View(),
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
