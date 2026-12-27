#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

#include <Core/Diagnostics/Log.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

#include "TransactionCapture.h"

// 객체 하나를 떠 두고 되쓰는 연산이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.14절).
namespace rocks::editor {

namespace {

// 참조 기록이 가리키는 객체를 붙잡는다. 기록부의 단계가 덮는 객체도 붙잡는다(사본은 기록부보다 오래
// 살 수 있다). 이미 회수된 객체는 건너뛴다(되쓰기가 그 필드의 실패로 알린다).
Result<void> PinCaptured(Allocator& allocator, ObjectRegistry& registry,
                         const ObjectAccessContext& access, TransactionField& field) noexcept {
    if (field.reference.Get() == nullptr) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> handles(allocator);
    if (auto listed = field.reference->AppendHandles(handles); !listed) {
        return listed;
    }

    if (auto reserved = field.pins.TryReserve(handles.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle handle : handles) {
        if (handle.IsNull()) {
            continue;
        }

        auto pin = registry.TryPin<Object>(access, handle);
        if (pin) {
            (void)field.pins.TryPushBack(Move(pin.Value()));
        } else if (pin.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(pin.Error());
        }
    }

    return Result<void>::Success();
}

// object의 저장되는 최상위 필드를 target.fields 뒤에 뜬다. 기록할 수 없는 필드는 Error 로그를
// 남긴다.
Result<void> CaptureFields(Allocator& allocator, ObjectRegistry& registry,
                           const ObjectAccessContext& access, ObjectHandle object,
                           TransactionTarget& target) noexcept {
    auto lease = registry.AcquireType(access, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (!detail::IsCapturedField(field)) {
            continue;
        }

        TransactionField captured(allocator);
        captured.confirmed = true;
        Result<void> kept =
            detail::CaptureField(allocator, registry, access, object, field.id, captured);
        if (kept) {
            kept = PinCaptured(allocator, registry, access, captured);
        }

        if (!kept) {
            Log::Error(LogEditorBackend,
                       "Field '{Field}' of object #{Slot} could not be captured ({Error})",
                       StringView(field.name.Data(), field.name.Size()), object.slot,
                       ErrorCodeName(kept.Error()));
            return kept;
        }

        if (auto pushed = target.fields.TryPushBack(Move(captured)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// target에 뜬 값과 object의 값을 맞바꾼다. 실패하면 둘 다 그대로다.
Result<void> ExchangeFields(Allocator& allocator, ObjectRegistry& registry,
                            const ObjectAccessContext& access, ObjectHandle object,
                            TransactionTarget& target) noexcept {
    Array<Guid> valueFields(allocator);
    Array<DetachedValue*> values(allocator);
    Array<Guid> referenceFields(allocator);
    Array<UndoReferenceValue*> references(allocator);
    for (TransactionField& field : target.fields) {
        const bool isReference = field.reference.Get() != nullptr;
        Result<void> added = (isReference ? referenceFields : valueFields).TryPushBack(field.field);
        if (added) {
            added = isReference ? references.TryPushBack(field.reference.Get())
                                : values.TryPushBack(field.box.Get());
        }

        if (!added) {
            return added;
        }
    }

    if (valueFields.IsEmpty() && referenceFields.IsEmpty()) {
        return Result<void>::Success();
    }

    return AssignDetachedValues(
        registry, access,
        UndoTarget{object, valueFields.View(),
                   Span<DetachedValue* const>(values.Data(), values.Size()), referenceFields.View(),
                   Span<UndoReferenceValue* const>(references.Data(), references.Size())});
}

} // namespace

Result<void> TransactionHistory::CaptureObject(ObjectHandle object,
                                               ObjectCapture& capture) noexcept {
    if (Reentered() || registry_.IsApplyingUndo() || openEditCount_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto entered = registry_.CheckEditEntry(access_); !entered) {
        return entered;
    }

    return CaptureInto(object, capture);
}

Result<void> TransactionHistory::CaptureInto(ObjectHandle object, ObjectCapture& capture) noexcept {
    auto made = UniquePtr<TransactionTarget>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    TransactionTarget& target = *made.Value();
    target.object = object;
    // 상자는 다시 할 쪽 값이다. 되쓰기는 이 기록을 다시 하기 방향으로 적용한다.
    target.redoSide = true;
    if (auto kept = CaptureFields(allocator_, registry_, access_, object, target); !kept) {
        return kept;
    }

    TransactionPackage package;
    PackageDirtyState state;
    const bool known = tracker_ != nullptr && TrackerPackageOf(object, package.package) &&
                       TrackerState(package.package, state);
    package.wasDirty = state.dirty || state.unsaved;
    package.saves = state.saves;
    capture.target_ = Move(made.Value());
    capture.package_ = package;
    capture.hasPackage_ = known;
    capture.readOnly_ = known && state.readOnly;
    return Result<void>::Success();
}

Result<void> TransactionHistory::CopyCapture(ObjectCapture& capture, ObjectHandle to) noexcept {
    if (capture.IsEmpty() || to == capture.Object()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Reentered() || registry_.IsApplyingUndo() || openEditCount_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto entered = registry_.CheckEditEntry(access_); !entered) {
        return entered;
    }

    auto made = UniquePtr<TransactionTarget>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 뜬 값을 to로 옮기고, 옮긴 값을 to에서 다시 뜬다(상자는 복사할 수 없다).
    if (auto moved = ExchangeFields(allocator_, registry_, access_, to, *capture.target_); !moved) {
        return moved;
    }

    TransactionTarget& target = *made.Value();
    target.object = capture.target_->object;
    target.redoSide = true;
    if (auto kept = CaptureFields(allocator_, registry_, access_, to, target); !kept) {
        if (auto returned = ExchangeFields(allocator_, registry_, access_, to, *capture.target_);
            !returned) {
            Log::Error(
                LogEditorBackend,
                "The captured state of object #{Slot} was lost while it was copied ({Error})",
                target.object.slot, ErrorCodeName(returned.Error()));
            capture = ObjectCapture{};
        }

        return kept;
    }

    capture.target_ = Move(made.Value());
    return Result<void>::Success();
}

Result<TransactionOutcome> TransactionHistory::RestoreObject(ObjectCapture& capture,
                                                             StringView title) noexcept {
    using Outcome = Result<TransactionOutcome>;
    if (capture.IsEmpty()) {
        return Outcome::Failure(ErrorCode::InvalidArgument);
    }

    if (auto idle = CheckIdle(); !idle) {
        return Outcome::Failure(idle.Error());
    }

    if (openEditCount_ != 0) {
        return Outcome::Failure(ErrorCode::Busy);
    }

    if (auto entered = registry_.CheckEditEntry(access_); !entered) {
        return Outcome::Failure(entered.Error());
    }

    auto step = UniquePtr<TransactionStep>::TryMake(allocator_, allocator_);
    if (!step) {
        return Outcome::Failure(step.Error());
    }

    if (auto reserved = step.Value()->targets.TryReserve(1); !reserved) {
        return Outcome::Failure(reserved.Error());
    }

    auto begun = Begin(title);
    if (!begun) {
        return Outcome::Failure(begun.Error());
    }

    // 뜬 내용을 다시 할 쪽에 든 단계 하나로 넣고 다시 하기 방향으로 적용한다. 상자와 패키지 기록이
    // 되쓰기 전 상태로 맞바뀌므로 닫으면 보통의 실행 취소 단계다.
    Transaction& transaction = *Open();
    Result<void> room = transaction.steps_.TryReserve(1);
    if (room && capture.hasPackage_) {
        room = transaction.packages_.TryPushBack(capture.package_);
    }

    Outcome applied = Outcome::Failure(ErrorCode::OutOfMemory);
    if (room) {
        TransactionStep& opened = *step.Value();
        (void)opened.targets.TryPushBack(Move(capture.target_));
        (void)transaction.steps_.TryPushBack(Move(step.Value()));
        applied = Apply(transaction, true);
        // 대상 하나는 쓰였거나 쓰이지 않았다. 쓰이지 않았으면 상자도 그대로다.
        if (opened.targets[0]->redoSide) {
            if (applied) {
                const ErrorCode error = applied.Value().objects.firstError;
                applied = Outcome::Failure(error != ErrorCode::None ? error
                                                                    : ErrorCode::PermissionDenied);
                // 적용이 바꾼 패키지 상태를 쓰기 전으로 돌린다.
                RestorePackagesOnDiscard(transaction);
            }

            capture.target_ = Move(opened.targets[0]);
            (void)transaction.steps_.TryPopBack();
        }
    }

    if (applied) {
        capture.hasPackage_ = false;
    } else {
        // 빈 Transaction은 End가 버리고 떼어 둔 redo 목록을 되살린다. 패키지 상태는 이미 맞다.
        transaction.packages_.Clear();
    }

    if (auto ended = End(begun.Value()); !ended) {
        platform::Fatal("A restore transaction could not be closed");
    }

    return applied;
}

} // namespace rocks::editor
