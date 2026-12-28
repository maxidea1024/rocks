#include <EditorBackend/Transactions/TransactionHistory.h>

#include <Core/Containers/HashMap.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>

// 떠 둔 값으로 뒤늦게 기록하거나 되돌리는 연산이다(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절
// EI13b2b). 무엇을 바꿀지 미리 알 수 없는 함수(에디터 버튼)를 부르는 명령이 쓴다.
namespace rocks::editor {

void ObjectCapture::DropField(const Guid& field) noexcept {
    if (IsEmpty()) {
        return;
    }

    Array<TransactionField>& fields = target_->fields;
    for (usize index = 0; index < fields.Size(); ++index) {
        if (fields[index].field == field) {
            (void)fields.TryRemoveAt(index, 1);
            break;
        }
    }

    if (fields.IsEmpty()) {
        *this = ObjectCapture{};
    }
}

Result<void> TransactionHistory::CaptureForRecord(ObjectHandle object,
                                                  ObjectCapture& capture) noexcept {
    // 진입 검사를 하지 않는다. 버튼 함수 안의 편집·취소가 객체를 처음 빌리는 때도 뜨기의 때이고,
    // 뜨기는 기록부를 바꾸지 않는다. 처음 바뀌기 전에 부르므로 값은 언제나 누르기 전의 것이다.
    AssetId package;
    if (tracker_ != nullptr && !TrackerPackageOf(object, package)) {
        capture = ObjectCapture{};
        return Result<void>::Success();
    }

    return CaptureInto(object, capture);
}

Result<void> TransactionHistory::ShareFirstPackages(Span<ObjectCapture> captures) const noexcept {
    HashMap<AssetId, TransactionPackage, SeededHash<AssetId>> firsts(allocator_);
    if (depth_ > 0) {
        // 뜨기는 패키지를 dirty로 만들지 않으므로 기록된 상태가 어느 사본의 상태보다 늦지 않다.
        for (const TransactionPackage& record :
             transactions_[transactions_.Size() - 1]->packages_) {
            if (auto added = firsts.Insert(record.package, record); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    for (ObjectCapture& capture : captures) {
        if (capture.IsEmpty() || !capture.hasPackage_) {
            continue;
        }

        const AssetId package = capture.package_.package;
        if (const TransactionPackage* first = firsts.Find(package)) {
            capture.package_ = *first;
        } else if (auto added = firsts.Insert(package, capture.package_); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> TransactionHistory::CollectOpenFields(Array<RecordedFieldId>& out) const noexcept {
    if (depth_ == 0) {
        return Result<void>::Success();
    }

    for (const UniquePtr<TransactionStep>& step : transactions_[transactions_.Size() - 1]->steps_) {
        for (const UniquePtr<TransactionTarget>& target : step->targets) {
            for (const TransactionField& field : target->fields) {
                if (!field.confirmed) {
                    continue;
                }

                if (auto added = out.TryPushBack(RecordedFieldId{target->object, field.field});
                    !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TransactionHistory::HoldOpen(uint64 id) noexcept {
    if (depth_ != 1 || id != openId_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (held_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    held_ = true;
    holdRefused_ = false;
    return Result<void>::Success();
}

Result<void> TransactionHistory::RecordCaptured(uint64 id, Span<ObjectCapture> captures) noexcept {
    if (auto entered = CheckStructuralEntry(); !entered) {
        return entered;
    }

    if (id != openId_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 확보한 자리가 남았으면 구조 진입점이 아직 도는 중이다. 그 진입점은 steps_의 자리를 센다.
    if (!reservedSteps_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    usize count = 0;
    usize fieldCount = 0;
    for (const ObjectCapture& capture : captures) {
        if (!capture.IsEmpty()) {
            ++count;
            fieldCount += capture.target_->fields.Size();
        }
    }

    if (count == 0) {
        return Result<void>::Success();
    }

    Transaction& transaction = *Open();
    auto made = UniquePtr<TransactionStep>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    TransactionStep& step = *made.Value();
    // 뜰 때의 고정이다. 다시 고정하다 실패하면 되돌릴 값의 참조가 회수되지 않게 돌려놓는다.
    Array<Array<RootRef<Object>>> oldPins(allocator_);
    Result<void> room = step.targets.TryReserve(count);
    if (room) {
        room = oldPins.TryReserve(fieldCount);
    }

    if (room) {
        room = transaction.steps_.TryReserve(transaction.steps_.Size() + 1);
    }

    if (room) {
        room = transaction.packages_.TryReserve(transaction.packages_.Size() + count);
    }

    if (!room) {
        return room;
    }

    // 뜰 때의 고정은 구조 단계가 덮는 객체도 붙잡는다. 기록에 들면 그런 객체를 놓아야 회수가 된다.
    // 붙잡지 못한 대상은 기록을 막지 않는다(적용이 그 객체의 실패로 알린다).
    ErrorCode pinError = ErrorCode::None;
    for (usize index = 0; pinError == ErrorCode::None && index < captures.Size(); ++index) {
        if (captures[index].IsEmpty()) {
            continue;
        }

        for (TransactionField& field : captures[index].target_->fields) {
            (void)oldPins.TryPushBack(Move(field.pins));
            if (auto kept = PinReferences(transaction, field);
                !kept && kept.Error() == ErrorCode::OutOfMemory) {
                pinError = kept.Error();
                break;
            }
        }
    }

    if (pinError != ErrorCode::None) {
        usize next = 0;
        for (ObjectCapture& capture : captures) {
            for (usize index = 0; !capture.IsEmpty() && next < oldPins.Size() &&
                                  index < capture.target_->fields.Size();
                 ++index) {
                capture.target_->fields[index].pins = Move(oldPins[next]);
                ++next;
            }
        }

        return Result<void>::Failure(pinError);
    }

    // 여기부터 실패하지 않는다. 상자는 되돌릴 쪽 값이다.
    for (ObjectCapture& capture : captures) {
        if (capture.IsEmpty()) {
            continue;
        }

        capture.target_->redoSide = false;
        (void)step.targets.TryPushBack(Move(capture.target_));
        if (capture.hasPackage_ && !HasPackage(transaction, capture.package_.package)) {
            (void)transaction.packages_.TryPushBack(capture.package_);
        }
    }

    (void)transaction.steps_.TryInsert(Move(made.Value()), 0);
    for (ObjectCapture& capture : captures) {
        const bool known = capture.hasPackage_;
        const AssetId package = capture.package_.package;
        capture = ObjectCapture{};
        if (known) {
            TrackerSetDirty(package, true);
        }
    }

    return Result<void>::Success();
}

Result<TransactionOutcome> TransactionHistory::RevertCaptured(Span<ObjectCapture> captures,
                                                              StringView title,
                                                              bool othersChanged) noexcept {
    using Outcome = Result<TransactionOutcome>;
    if (Reentered() || recordNotifying_ > 0 || replacing_ || preparing_ || openEditCount_ != 0) {
        return Outcome::Failure(ErrorCode::Busy);
    }

    if (auto entered = registry_.CheckEditEntry(access_); !entered) {
        return Outcome::Failure(entered.Error());
    }

    // 목록에 넣지 않은 Transaction으로 적용한다(Cancel이 목록에서 뗀 뒤 적용하는 것과 같다).
    auto made = UniquePtr<Transaction>::TryMake(allocator_, allocator_, uint64{0});
    if (!made) {
        return Outcome::Failure(made.Error());
    }

    Transaction& transaction = *made.Value();
    auto opened = UniquePtr<TransactionStep>::TryMake(allocator_, allocator_);
    if (!opened) {
        return Outcome::Failure(opened.Error());
    }

    transaction.outsideChange_ = othersChanged;
    TransactionStep& step = *opened.Value();
    // step.targets와 같은 순서의 captures 색인이다(실패하면 제자리에 돌려놓는다).
    Array<usize> sources(allocator_);
    Result<void> room = transaction.title_.TryAssign(title);
    if (room) {
        room = sources.TryReserve(captures.Size());
    }

    if (room) {
        room = step.targets.TryReserve(captures.Size());
    }

    if (room) {
        room = transaction.packages_.TryReserve(captures.Size());
    }

    if (room) {
        room = transaction.steps_.TryPushBack(Move(opened.Value()));
    }

    if (!room) {
        return Outcome::Failure(room.Error());
    }

    for (usize index = 0; index < captures.Size(); ++index) {
        ObjectCapture& capture = captures[index];
        if (capture.IsEmpty()) {
            continue;
        }

        capture.target_->redoSide = false;
        (void)sources.TryPushBack(index);
        (void)step.targets.TryPushBack(Move(capture.target_));
        if (capture.hasPackage_ && !HasPackage(transaction, capture.package_.package)) {
            (void)transaction.packages_.TryPushBack(capture.package_);
        }
    }

    Outcome applied = Apply(transaction, false);
    for (usize index = 0; index < sources.Size(); ++index) {
        ObjectCapture& capture = captures[sources[index]];
        if (applied) {
            capture = ObjectCapture{};
        } else {
            // 아무것도 쓰지 않았다.
            capture.target_ = Move(step.targets[index]);
        }
    }

    return applied;
}

} // namespace rocks::editor
