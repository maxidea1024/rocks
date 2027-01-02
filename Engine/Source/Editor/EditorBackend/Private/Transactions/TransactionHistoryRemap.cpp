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

// 필드 기록 하나를 object의 지금 형에 묶는다(코어 CN-D32).
Result<void> RebindRecord(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle object, TransactionField& field) noexcept {
    return field.box.Get() != nullptr
               ? RebindUndoValue(registry, access, object, *field.box)
               : RebindUndoReferences(registry, access, object, *field.reference);
}

// 다시 묶기 오류가 "지금 형에 맞는 자리가 없다"인지다(그 필드 기록을 버린다).
bool IsUnfitRecord(ErrorCode error) noexcept {
    return error == ErrorCode::NotFound || error == ErrorCode::TypeMismatch;
}

} // namespace

usize TransactionHistory::RebindRevived(TransactionTarget& target) noexcept {
    usize dropped = 0;
    bool pending = false;
    for (usize index = target.fields.Size(); index > 0; --index) {
        const Result<void> rebound =
            RebindRecord(registry_, access_, target.object, target.fields[index - 1]);
        if (rebound) {
            continue;
        }

        if (IsUnfitRecord(rebound.Error())) {
            (void)target.fields.TryRemoveAt(index - 1, 1);
            ++dropped;
            continue;
        }

        pending = true;
    }

    target.needsRebind = pending;
    return dropped;
}

Result<void> TransactionHistory::AddDroppedObjects(ObjectRemapTable& table) const noexcept {
    // 뺀 객체를 owner로 둔 항목이 또 빠질 수 있어 더 늘지 않을 때까지 본다.
    Array<ObjectHandle> dropped(allocator_);
    for (;;) {
        dropped.Clear();
        for (const UniquePtr<Transaction>& transaction : transactions_) {
            for (const TransactionStepLink& step : transaction->steps_) {
                if (!step->IsStructural()) {
                    continue;
                }

                if (auto collected = step->structural->CollectDropped(table, dropped); !collected) {
                    return collected;
                }
            }
        }

        auto added = table.AddEnded(dropped.View());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value() == 0) {
            return Result<void>::Success();
        }
    }
}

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
                     "The undo history could not follow the replaced objects ({Error}); it was "
                     "reset",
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

    if (auto widened = AddDroppedObjects(table); !widened) {
        Log::Warning(LogEditorBackend,
                     "The undo history could not follow the replaced objects ({Error}); it was "
                     "reset",
                     ErrorCodeName(widened.Error()));
        RequestReset();
        replaceChanged_ = true;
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

        // 지금 없는 대상(구조 단계 hold)은 묶을 형이 없다 — 되살린 뒤 적용이 묶게 표시한다(Apply가
        // RebindRevived를 부른다).
        auto living = IsHistoryRemapAlive(registry_, access_, target.object);
        if (!living) {
            fail(living.Error());
            return;
        }

        const bool alive = living.Value();
        target.needsRebind = target.needsRebind || (!alive && table.HasRevisedTypes());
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
            const Result<void> rebound = RebindRecord(registry_, access_, target.object, field);
            if (rebound) {
                ++outcome.rebound;
                continue;
            }

            if (IsUnfitRecord(rebound.Error())) {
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

    ++remapPass_;
    for (UniquePtr<Transaction>& transaction : transactions_) {
        for (TransactionStepLink& step : transaction->steps_) {
            // 되돌리기 거래가 함께 쥔 단계는 이미 바꿨다(15.16절 10).
            if (step->remapPass == remapPass_) {
                continue;
            }

            step->remapPass = remapPass_;
            if (step->IsStructural()) {
                const usize entries = step->structural->BoxCount();
                auto remapped = step->structural->RemapObjects(table);
                if (!remapped) {
                    if (remapped.Error() == ErrorCode::Destroyed) {
                        ++endedSteps;
                    } else {
                        fail(remapped.Error());
                    }
                } else {
                    structuralChanged = structuralChanged || remapped.Value();
                    const usize kept = step->structural->BoxCount();
                    outcome.droppedEntries += entries > kept ? entries - kept : 0;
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
                     "The undo history could not follow the replaced objects ({Error}); it was "
                     "reset",
                     ErrorCodeName(failure));
        RequestReset();
        replaceChanged_ = true;
        outcome.reset = true;
        return Result<ObjectRemapOutcome>::Success(outcome);
    }

    if (endedSteps > 0) {
        // 항목만 뺄 수 없는 단계다(Level이 끝남 등).
        Log::Info(LogEditorBackend,
                  "{Count} undo step(s) depend on object(s) that no longer exist; the undo history "
                  "was reset",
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

    if (outcome.droppedEntries > 0) {
        Log::Warning(LogEditorBackend,
                     "{Count} recorded change(s) of replaced or removed objects can no longer be "
                     "undone; they were dropped from the undo history",
                     outcome.droppedEntries);
    }

    if (outcome.droppedFields + outcome.droppedTargets + outcome.clearedReferences +
            outcome.droppedTransactions >
        0) {
        Log::Info(LogEditorBackend,
                  "The object replacement dropped {Fields} recorded field value(s) and {Targets} "
                  "recorded object(s) and cleared {References} reference(s) to ended objects; "
                  "{Transactions} undo step(s) became empty and were removed",
                  outcome.droppedFields, outcome.droppedTargets, outcome.clearedReferences,
                  outcome.droppedTransactions);
    }

    return Result<ObjectRemapOutcome>::Success(outcome);
}

} // namespace rocks::editor
