#include <EditorBackend/Selection/SelectionSet.h>

#include "SelectionStep.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Fatal.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/EditorBackendLog.h>

namespace rocks::editor {

namespace {

// to를 from으로 바꾼다(실패하면 to는 그대로다).
Result<void> AssignHandles(Array<ObjectHandle>& to, Span<const ObjectHandle> from) noexcept {
    if (auto reserved = to.TryReserve(from.Size()); !reserved) {
        return reserved;
    }

    to.Clear();
    return to.TryAppend(from);
}

bool SameSequence(Span<const ObjectHandle> left, Span<const ObjectHandle> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

SelectionSet::SelectionSet(Allocator& allocator, EditDocument& document) noexcept
    : document_(document), allocator_(allocator), elements_(allocator), index_(allocator),
      listeners_(allocator) {
}

SelectionSet::~SelectionSet() {
    // 남은 선택 단계가 해제된 집합을 가리키게 된다 — 계약 위반이다(18.4절 수명).
    if (liveSteps_ != 0) {
        platform::Fatal("A selection set is destroyed while selection steps that point at it are "
                        "still recorded; reset the transaction history first");
    }
}

Result<SelectionOutcome> SelectionSet::BuildNext(const SelectionEdit& edit,
                                                 Span<const ObjectHandle> current,
                                                 const SelectionFilter* filter,
                                                 Array<ObjectHandle>& next) const noexcept {
    SelectionOutcome outcome;
    // current에 든 handle인지다(색인은 살아 있지 않은 원소도 담을 수 있다 — current는 산 것만).
    auto selected = [&](ObjectHandle handle) noexcept {
        return index_.Contains(handle) && document_.Contains(handle);
    };
    // edit.handles 안의 중복을 거른다(처음 것만 쓴다).
    HashSet<ObjectHandle> seen(allocator_);
    if (auto reserved = seen.Reserve(edit.handles.Size()); !reserved) {
        return Result<SelectionOutcome>::Failure(reserved.Error());
    }

    // 넣을 handle이면 참이다(처음 보는 문서의 살아 있는 고를 수 있는 객체 — 아니면 skipped·
    // unselectable을 센다). 넣는 쪽은 모두 이 관문을 지난다(명령 밖 Apply 포함 — 41장 41.5절 1).
    // filter는 새로 고르는 것만 묻는다(51장 51.8절).
    auto admit = [&](ObjectHandle handle) noexcept {
        auto added = seen.Add(handle);
        if (!added || added.Value() != InsertOutcome::Inserted) {
            return false;
        }

        if (!document_.Contains(handle)) {
            ++outcome.skipped;
            return false;
        }

        if (!document_.IsSelectable(handle)) {
            ++outcome.unselectable;
            return false;
        }

        if (filter != nullptr && filter->IsBound() && !selected(handle) &&
            !filter->Execute(document_.Id(), handle)) {
            ++outcome.refused;
            return false;
        }

        return true;
    };

    switch (edit.mode) {
    case SelectionMode::Replace:
        for (const ObjectHandle handle : edit.handles) {
            if (admit(handle)) {
                if (auto pushed = next.TryPushBack(handle); !pushed) {
                    return Result<SelectionOutcome>::Failure(pushed.Error());
                }

                outcome.added += selected(handle) ? 0 : 1;
            }
        }

        // 넣을 것이 없고 고를 수 없거나 거부된 것을 받았으면 그대로 둔다(WorldSettings만 누른
        // Replace가 선택을 비우지 않게 — 41장 41.5절 1, 51장 51.8절).
        if (next.IsEmpty() && (outcome.unselectable != 0 || outcome.refused != 0)) {
            if (auto copied = AssignHandles(next, current); !copied) {
                return Result<SelectionOutcome>::Failure(copied.Error());
            }

            break;
        }

        for (const ObjectHandle handle : current) {
            outcome.removed += seen.Contains(handle) && document_.Contains(handle) ? 0 : 1;
        }

        break;
    case SelectionMode::Add:
        if (auto copied = AssignHandles(next, current); !copied) {
            return Result<SelectionOutcome>::Failure(copied.Error());
        }

        for (const ObjectHandle handle : edit.handles) {
            if (!selected(handle) && admit(handle)) {
                if (auto pushed = next.TryPushBack(handle); !pushed) {
                    return Result<SelectionOutcome>::Failure(pushed.Error());
                }

                ++outcome.added;
            }
        }

        break;
    case SelectionMode::Remove:
        for (const ObjectHandle handle : edit.handles) {
            (void)seen.Add(handle);
        }

        for (const ObjectHandle handle : current) {
            if (seen.Contains(handle)) {
                ++outcome.removed;
                continue;
            }

            if (auto pushed = next.TryPushBack(handle); !pushed) {
                return Result<SelectionOutcome>::Failure(pushed.Error());
            }
        }

        break;
    case SelectionMode::Toggle: {
        // 있는 것은 빼고(제자리 순서 유지) 없는 것은 끝에 붙인다.
        HashSet<ObjectHandle> dropped(allocator_);
        Array<ObjectHandle> appended(allocator_);
        for (const ObjectHandle handle : edit.handles) {
            if (selected(handle)) {
                auto added = seen.Add(handle);
                if (added && added.Value() == InsertOutcome::Inserted) {
                    if (auto marked = dropped.Add(handle); !marked) {
                        return Result<SelectionOutcome>::Failure(marked.Error());
                    }
                }

                continue;
            }

            if (admit(handle)) {
                if (auto pushed = appended.TryPushBack(handle); !pushed) {
                    return Result<SelectionOutcome>::Failure(pushed.Error());
                }
            }
        }

        for (const ObjectHandle handle : current) {
            if (dropped.Contains(handle)) {
                ++outcome.removed;
                continue;
            }

            if (auto pushed = next.TryPushBack(handle); !pushed) {
                return Result<SelectionOutcome>::Failure(pushed.Error());
            }
        }

        if (auto pushed = next.TryAppend(appended.View()); !pushed) {
            return Result<SelectionOutcome>::Failure(pushed.Error());
        }

        outcome.added = appended.Size();
        break;
    }
    case SelectionMode::Clear:
        outcome.removed = current.Size();
        break;
    }

    return Result<SelectionOutcome>::Success(outcome);
}

Result<bool> SelectionSet::WouldChange(const SelectionEdit& edit, SelectionOutcome* outcome,
                                       const SelectionFilter* filter) const noexcept {
    // Prune한 뒤의 목록(살아 있는 원소만)을 지역에 만든다(이 집합은 바꾸지 않는다).
    Array<ObjectHandle> live(allocator_);
    if (auto reserved = live.TryReserve(elements_.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (const ObjectHandle handle : elements_) {
        if (document_.Contains(handle)) {
            (void)live.TryPushBack(handle);
        }
    }

    Array<ObjectHandle> next(allocator_);
    auto built = BuildNext(edit, live.View(), filter, next);
    if (!built) {
        return Result<bool>::Failure(built.Error());
    }

    if (outcome != nullptr) {
        *outcome = built.Value();
    }

    return Result<bool>::Success(!SameSequence(next.View(), live.View()));
}

Result<SelectionOutcome> SelectionSet::Apply(const SelectionEdit& edit,
                                             const SelectionFilter* filter) noexcept {
    TransactionHistory& history = document_.History();
    // 열린 Transaction이 없으면(NotFound) 기록하지 않고 바꾼다. 그 밖의 거부(적용 중·Registry undo
    // 적용 중·기록 통지 중, 열린 Transaction이면 열린 편집·끌기)는 Busy 등이다(합치기 경로 포함).
    if (auto entry = history.CheckStructuralEntry();
        !entry && entry.Error() != ErrorCode::NotFound) {
        return Result<SelectionOutcome>::Failure(entry.Error());
    }

    if (auto entry = document_.CheckSelectionEntry(); !entry) {
        return Result<SelectionOutcome>::Failure(entry.Error());
    }

    // 검사를 통과한 뒤에 뺀다(거부하면 선택이 그대로다).
    (void)Prune();
    Array<ObjectHandle> next(allocator_);
    auto built = BuildNext(edit, elements_.View(), filter, next);
    if (!built) {
        return built;
    }

    const SelectionOutcome outcome = built.Value();
    if (SameSequence(next.View(), elements_.View())) {
        return Result<SelectionOutcome>::Success(outcome);
    }

    if (auto reserved = index_.Reserve(next.Size()); !reserved) {
        return Result<SelectionOutcome>::Failure(reserved.Error());
    }

    if (history.IsOpen()) {
        // 같은 Transaction의 마지막 단계가 이 집합의 선택 단계면 합친다(18.4절 기록 4항).
        if (lastStep_ != nullptr && lastTransaction_ == history.OpenId() &&
            history.LastOpenStep() == lastStep_) {
            if (auto merged = lastStep_->SetAfter(next.View()); !merged) {
                return Result<SelectionOutcome>::Failure(merged.Error());
            }
        } else {
            if (auto reserved = history.ReserveStructural(); !reserved) {
                return Result<SelectionOutcome>::Failure(reserved.Error());
            }

            auto made = UniquePtr<detail::SelectionStep>::TryMake(allocator_, allocator_, *this);
            if (!made) {
                history.CancelReservation(1);
                return Result<SelectionOutcome>::Failure(made.Error());
            }

            if (auto initialized = made.Value()->Init(elements_.View(), next.View());
                !initialized) {
                history.CancelReservation(1);
                return Result<SelectionOutcome>::Failure(initialized.Error());
            }

            detail::SelectionStep* step = made.Value().Get();
            UniquePtr<StructuralStep> recorded = Move(made.Value());
            if (auto added = history.RecordStructural(recorded); !added) {
                history.CancelReservation(1);
                return Result<SelectionOutcome>::Failure(added.Error());
            }

            lastStep_ = step;
            lastTransaction_ = history.OpenId();
        }
    }

    Replace(next);
    Changed(SelectionCause::Command);
    return Result<SelectionOutcome>::Success(outcome);
}

usize SelectionSet::Prune() noexcept {
    return PruneWith([this](ObjectHandle handle) noexcept { return document_.Contains(handle); });
}

usize SelectionSet::PruneUnselectable() noexcept {
    return PruneWith([this](ObjectHandle handle) noexcept {
        return document_.Contains(handle) && document_.IsSelectable(handle);
    });
}

template <class Keeps>
usize SelectionSet::PruneWith(Keeps keeps) noexcept {
    usize dead = 0;
    for (const ObjectHandle handle : elements_) {
        dead += keeps(handle) ? 0 : 1;
    }

    if (dead == 0) {
        return 0;
    }

    // 줄이기만 하므로 색인 확보는 이미 충분하다. 목록 할당이 실패하면 그 자리에서 지운다.
    Array<ObjectHandle> next(allocator_);
    if (next.TryReserve(elements_.Size() - dead)) {
        for (const ObjectHandle handle : elements_) {
            if (keeps(handle)) {
                (void)next.TryPushBack(handle);
            }
        }

        Replace(next);
    } else {
        for (usize index = elements_.Size(); index > 0; --index) {
            if (!keeps(elements_[index - 1])) {
                (void)index_.Erase(elements_[index - 1]);
                (void)elements_.TryRemoveAt(index - 1, 1);
            }
        }
    }

    Changed(SelectionCause::Prune);
    return dead;
}

Result<bool> SelectionSet::Assign(Span<const ObjectHandle> list, SelectionCause cause) noexcept {
    Array<ObjectHandle> next(allocator_);
    if (auto reserved = next.TryReserve(list.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (const ObjectHandle handle : list) {
        if (!document_.Contains(handle)) {
            Log::Warning(LogEditorBackend,
                         "Object #{Slot} in a recorded selection is not alive; it is not selected",
                         handle.slot);
            continue;
        }

        (void)next.TryPushBack(handle);
    }

    if (SameSequence(next.View(), elements_.View())) {
        return Result<bool>::Success(false);
    }

    if (auto reserved = index_.Reserve(next.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    Replace(next);
    Changed(cause);
    return Result<bool>::Success(true);
}

void SelectionSet::Replace(Array<ObjectHandle>& next) noexcept {
    elements_ = Move(next);
    index_.Clear();
    for (const ObjectHandle handle : elements_) {
        (void)index_.Add(handle);
    }
}

void SelectionSet::Changed(SelectionCause cause) noexcept {
    ++serial_;
    if (batchDepth_ > 0) {
        // 섞이면 명령을 앞세운다(화면이 명령 변경을 놓치지 않게). 그 밖에는 마지막 것이다.
        if (!pending_ || pendingCause_ != SelectionCause::Command) {
            pendingCause_ = cause;
        }

        pending_ = true;
        return;
    }

    const SelectionEvent event{serial_, cause};
    // 발행 중 추가된 구독자는 이번 발행을 받지 않는다.
    const usize count = listeners_.Size();
    ++emitting_;
    for (usize index = 0; index < count; ++index) {
        if (SelectionListener* listener = listeners_[index]) {
            listener->OnSelectionChanged(*this, event);
        }
    }

    if (--emitting_ == 0 && listenerRemoved_) {
        listenerRemoved_ = false;
        for (usize index = listeners_.Size(); index > 0; --index) {
            if (listeners_[index - 1] == nullptr) {
                (void)listeners_.TryRemoveAt(index - 1, 1);
            }
        }
    }
}

Result<void> SelectionSet::AddListener(SelectionListener& listener) noexcept {
    for (const SelectionListener* each : listeners_) {
        if (each == &listener) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return listeners_.TryPushBack(&listener);
}

void SelectionSet::RemoveListener(SelectionListener& listener) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index] != &listener) {
            continue;
        }

        if (emitting_ > 0) {
            listeners_[index] = nullptr;
            listenerRemoved_ = true;
        } else {
            (void)listeners_.TryRemoveAt(index, 1);
        }

        return;
    }
}

void SelectionSet::BeginBatch() noexcept {
    ++batchDepth_;
}

void SelectionSet::EndBatch() noexcept {
    if (batchDepth_ == 0 || --batchDepth_ > 0 || !pending_) {
        return;
    }

    pending_ = false;
    // serial_은 이미 올렸다 — 통지만 한다.
    --serial_;
    Changed(pendingCause_);
}

} // namespace rocks::editor
