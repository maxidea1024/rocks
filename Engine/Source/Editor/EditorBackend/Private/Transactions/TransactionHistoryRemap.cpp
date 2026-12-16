#include <EditorBackend/Transactions/TransactionHistory.h>

#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>

// 기록부의 reload remap이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 3 — Sparks
// reload가 끝낸 옛 객체의 기록을 새 객체·새 revision에 다시 잇는다).
namespace rocks::editor {

namespace {

// 참조 기록·값 상자 handle 교체의 replace 문맥이다(바꾼 수와 null로 지운 수를 센다).
struct HistoryRemapCount {
    const ObjectRemapTable* table = nullptr;
    usize replaced = 0;
    usize cleared = 0;
};

ObjectHandle CountHistoryRemap(void* user, ObjectHandle handle) noexcept {
    auto& count = *static_cast<HistoryRemapCount*>(user);
    if (handle.IsNull()) {
        return handle;
    }

    const ObjectHandle fresh = count.table->Fresh(handle);
    if (!fresh.IsNull()) {
        ++count.replaced;
        return fresh;
    }

    if (count.table->IsEnded(handle)) {
        ++count.cleared;
        return ObjectHandle{};
    }

    return handle;
}

// 대상이 지금 살아 있는지다. 회수된 handle(StaleHandle)과 Alive가 아닌 상태(Unreachable 등)는
// 없음이고, 그 밖의 오류(WrongThread 등 계약 위반)는 그대로 돌려준다(조용히 묶기를 건너뛰지
// 않는다).
Result<bool> IsHistoryRemapAlive(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle handle) noexcept {
    auto state = registry.InspectLifecycle(access, handle);
    if (!state) {
        if (state.Error() == ErrorCode::StaleHandle) {
            return Result<bool>::Success(false);
        }

        return Result<bool>::Failure(state.Error());
    }

    return Result<bool>::Success(state.Value() == ObjectLifecycle::Alive);
}

} // namespace

Result<ObjectRemapOutcome>
TransactionHistory::RemapObjects(const ObjectRemapInput& input) noexcept {
    if (!replacing_) {
        return Result<ObjectRemapOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRemapOutcome outcome;
    ObjectRemapTable table(allocator_);
    if (auto built = table.Build(input); !built) {
        if (built.Error() == ErrorCode::InvalidArgument) {
            return Result<ObjectRemapOutcome>::Failure(ErrorCode::InvalidArgument);
        }

        // 표를 만들지 못하면 옛 객체를 가리키는 기록을 남길 수 없다 — 구간 끝에 비운다.
        Log::Warning(LogEditorBackend,
                     "The undo history could not be remapped after the Sparks reload ({Error}); "
                     "it was reset",
                     ErrorCodeName(built.Error()));
        RequestReset();
        replaceChanged_ = true;
        outcome.reset = true;
        return Result<ObjectRemapOutcome>::Success(outcome);
    }

    if (table.IsEmpty()) {
        return Result<ObjectRemapOutcome>::Success(outcome);
    }

    // 이미 비우기가 예약됐으면(앞 Remap의 reset 포함) 걷지 않는다 — 구간 끝에 모두 비운다.
    if (resetRequested_) {
        outcome.reset = true;
        return Result<ObjectRemapOutcome>::Success(outcome);
    }

    HistoryRemapCount count{&table};
    usize endedSteps = 0;
    bool structuralChanged = false;
    ErrorCode failure = ErrorCode::None;
    const auto fail = [&failure](ErrorCode error) noexcept {
        failure = failure == ErrorCode::None ? error : failure;
    };

    // 값 대상 하나를 바꾼다(빈 대상이 되면 호출자가 뺀다).
    const auto remapTarget = [&](TransactionTarget& target) noexcept {
        const ObjectHandle fresh = table.Fresh(target.object);
        const bool moved = !fresh.IsNull();
        if (moved) {
            target.object = fresh;
            ++count.replaced;
        }

        // 지금 없는 대상(구조 단계 hold)은 묶지 않는다 — 되살린 뒤 적용이 필드마다 모양을 맞춘다.
        auto living = IsHistoryRemapAlive(registry_, access_, target.object);
        if (!living) {
            fail(living.Error());
            return;
        }

        const bool alive = living.Value();
        bool revise = moved && alive;
        if (!moved && alive && table.HasRevisedTypes()) {
            auto lease = registry_.AcquireType(access_, target.object);
            if (!lease) {
                fail(lease.Error());
                return;
            }

            revise = table.IsRevised(lease.Value().Id());
        }

        for (usize index = target.fields.Size(); revise && index > 0; --index) {
            TransactionField& field = target.fields[index - 1];
            const Result<void> rebound =
                field.box.Get() != nullptr
                    ? RebindUndoValue(registry_, access_, target.object, *field.box)
                    : RebindUndoReferences(registry_, access_, target.object, *field.reference);
            if (rebound) {
                ++outcome.rebound;
                continue;
            }

            if (rebound.Error() == ErrorCode::NotFound ||
                rebound.Error() == ErrorCode::TypeMismatch) {
                (void)target.fields.TryRemoveAt(index - 1, 1);
                ++outcome.droppedFields;
                continue;
            }

            fail(rebound.Error());
        }

        for (TransactionField& field : target.fields) {
            if (field.box.Get() != nullptr) {
                auto replaced = ReplaceUndoValueHandles(registry_, access_, *field.box,
                                                        &CountHistoryRemap, &count);
                if (!replaced) {
                    fail(replaced.Error());
                }
            }

            if (field.reference.Get() != nullptr) {
                (void)field.reference->ReplaceTargets(&CountHistoryRemap, &count);
            }
        }
    };

    for (UniquePtr<Transaction>& transaction : transactions_) {
        for (UniquePtr<TransactionStep>& step : transaction->steps_) {
            if (step->IsStructural()) {
                auto remapped = step->structural->RemapObjects(table);
                if (!remapped) {
                    if (remapped.Error() == ErrorCode::Destroyed) {
                        ++endedSteps;
                    } else {
                        fail(remapped.Error());
                    }
                } else {
                    structuralChanged = structuralChanged || remapped.Value();
                }

                continue;
            }

            for (usize index = step->targets.Size(); index > 0; --index) {
                TransactionTarget& target = *step->targets[index - 1];
                if (table.IsEnded(target.object)) {
                    // 되돌릴 객체가 없다.
                    (void)step->targets.TryRemoveAt(index - 1, 1);
                    ++outcome.droppedTargets;
                    continue;
                }

                remapTarget(target);
                if (target.fields.IsEmpty()) {
                    (void)step->targets.TryRemoveAt(index - 1, 1);
                }
            }
        }
    }

    outcome.replaced = count.replaced;
    outcome.clearedReferences = count.cleared;
    if (failure != ErrorCode::None) {
        // 일부만 바뀐 기록을 남기지 않는다 — 구간 끝에 비운다.
        Log::Warning(LogEditorBackend,
                     "The undo history could not be remapped after the Sparks reload ({Error}); "
                     "it was reset",
                     ErrorCodeName(failure));
        RequestReset();
        replaceChanged_ = true;
        outcome.reset = true;
        return Result<ObjectRemapOutcome>::Success(outcome);
    }

    if (endedSteps > 0) {
        // 한 단계만 빼면 뒤 Transaction이 그 결과에 기대므로 일부만 남기지 않는다.
        Log::Info(LogEditorBackend,
                  "The Sparks reload ended object(s) that {Count} undo step(s) restore or "
                  "reattach; the undo history was reset",
                  endedSteps);
        RequestReset();
        replaceChanged_ = true;
        outcome.reset = true;
        return Result<ObjectRemapOutcome>::Success(outcome);
    }

    outcome.droppedTransactions = DropNoEffect();
    RefreshAllPins();
    // 기록부가 쥔 것이 바뀌었을 때만 구간 끝에 HistoryChanged를 낸다(15.13절 2).
    if (structuralChanged || outcome.replaced + outcome.rebound + outcome.clearedReferences +
                                     outcome.droppedFields + outcome.droppedTargets +
                                     outcome.droppedTransactions >
                                 0) {
        replaceChanged_ = true;
    }

    if (outcome.droppedFields + outcome.droppedTargets + outcome.clearedReferences +
            outcome.droppedTransactions >
        0) {
        Log::Info(LogEditorBackend,
                  "The Sparks reload dropped {Fields} recorded field value(s) and {Targets} "
                  "recorded object(s) and cleared {References} reference(s) to ended objects; "
                  "{Transactions} undo step(s) became empty and were removed",
                  outcome.droppedFields, outcome.droppedTargets, outcome.clearedReferences,
                  outcome.droppedTransactions);
    }

    return Result<ObjectRemapOutcome>::Success(outcome);
}

} // namespace rocks::editor
