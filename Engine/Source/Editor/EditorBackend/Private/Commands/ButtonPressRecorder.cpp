#include "ButtonPressRecorder.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectRecord.h>

#include "../Transactions/TransactionCapture.h"

namespace rocks::editor {

ButtonPressRecorder::ButtonPressRecorder(Allocator& allocator, TransactionHistory& history) noexcept
    : allocator_(allocator), history_(history), known_(allocator), numbers_(allocator),
      watched_(allocator), captures_(allocator) {
}

Result<void> ButtonPressRecorder::OnBeforeWrite(ObjectHandle object,
                                                EditorWriteCertainty certainty) noexcept {
    const bool certain = certainty == EditorWriteCertainty::Writes;
    const uint32* known = known_.Find(object);
    if (known == nullptr) {
        // 앞 값을 모르는 객체로 먼저 적는다. 실패한 뒤 다시 알려지면 값이 이미 바뀌었을 수 있어
        // 그때 뜨면 앞 값이 아니다.
        Result<uint32> watched = Result<uint32>::Failure(ErrorCode::OutOfMemory);
        if (known_.Insert(object, UnknownObject)) {
            watched = Watch(object);
        }

        if (!watched) {
            // 확실한 쓰기는 막히므로 바뀌지 않는다. 빌리는 코드는 막을 수 없다.
            if (!certain) {
                Miss(object);
            }

            return Result<void>::Failure(watched.Error());
        }

        uint32* slot = known_.Find(object);
        *slot = watched.Value();
        known = slot;
    }

    if (*known == SkippedObject) {
        return Result<void>::Success();
    }

    if (*known == UnknownObject) {
        if (!certain) {
            Miss(object);
        }

        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const Watched& entry = watched_[*known];
    if (entry.markError != ErrorCode::None) {
        if (!certain && entry.captureError != ErrorCode::None) {
            Miss(object);
        }

        return Result<void>::Failure(entry.markError);
    }

    if (certain && entry.captureError != ErrorCode::None) {
        return Result<void>::Failure(entry.captureError);
    }

    return certain && captures_[*known].IsReadOnly()
               ? Result<void>::Failure(ErrorCode::PermissionDenied)
               : Result<void>::Success();
}

Result<void> ButtonPressRecorder::OnCreated(ObjectHandle object) noexcept {
    auto added = known_.Insert(object, SkippedObject);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

void ButtonPressRecorder::Miss(ObjectHandle object) noexcept {
    missed_ = true;
    history_.MarkPackages(Span<const ObjectHandle>(&object, 1));
}

Result<uint32> ButtonPressRecorder::Watch(ObjectHandle object) noexcept {
    using Out = Result<uint32>;
    const usize index = watched_.Size();
    if (auto room = watched_.TryEnsureCapacity(index + 1); !room) {
        return Out::Failure(room.Error());
    }

    if (auto room = captures_.TryEnsureCapacity(index + 1); !room) {
        return Out::Failure(room.Error());
    }

    Watched entry{.object = object, .marks = Array<FieldMark>(allocator_)};
    ObjectCapture capture;
    if (auto captured = history_.CaptureForRecord(object, capture); !captured) {
        entry.captureError = captured.Error();
    } else if (capture.IsEmpty()) {
        return Out::Success(SkippedObject);
    }

    if (auto marked = MarkFields(object, entry.marks); !marked) {
        Log::Error(LogEditorBackend,
                   "Object #{Slot} cannot be compared after an editor button ran ({Error})",
                   object.slot, ErrorCodeName(marked.Error()));
        entry.marks.Clear();
        entry.markError = marked.Error();
    } else if (entry.marks.IsEmpty()) {
        // 저장되는 필드가 없으면 바뀔 것도 없다.
        return Out::Success(SkippedObject);
    }

    (void)watched_.TryPushBack(Move(entry));
    (void)captures_.TryPushBack(Move(capture));
    return Out::Success(static_cast<uint32>(index));
}

Result<void> ButtonPressRecorder::MarkRecordedFields() noexcept {
    Array<RecordedFieldId> recorded(allocator_);
    if (auto collected = history_.CollectOpenFields(recorded); !collected) {
        return collected;
    }

    for (const RecordedFieldId& each : recorded) {
        const uint32* known = known_.Find(each.object);
        if (known == nullptr || *known >= watched_.Size()) {
            continue;
        }

        for (FieldMark& mark : watched_[*known].marks) {
            mark.recorded = mark.recorded || mark.field == each.field;
        }
    }

    return Result<void>::Success();
}

Result<void> ButtonPressRecorder::KeepChanges() noexcept {
    ErrorCode error = ErrorCode::None;
    const auto fail = [&error](ErrorCode cause) noexcept {
        error = error == ErrorCode::None ? cause : error;
    };
    if (auto shared = TransactionHistory::ShareFirstPackages(allocator_, captures_.View());
        !shared) {
        fail(shared.Error());
    }

    // 무엇이 기록됐는지 모르면 같은 필드도 버리지 않는다.
    const Result<void> marks = MarkRecordedFields();
    const bool keepSame = !marks;
    if (!marks) {
        fail(marks.Error());
    }

    for (usize index = 0; index < watched_.Size(); ++index) {
        const Watched& entry = watched_[index];
        ObjectCapture& capture = captures_[index];
        if (entry.markError != ErrorCode::None) {
            continue;
        }

        Array<FieldMark> now(allocator_);
        auto marked = MarkFields(entry.object, now);
        bool changed = !marked;
        if (!marked) {
            // 함수가 없앤 객체나 없앤 객체를 가리키는 객체다. 되돌릴 수 있게 모두 남긴다.
            if (marked.Error() != ErrorCode::StaleHandle &&
                marked.Error() != ErrorCode::Destroyed) {
                fail(marked.Error());
            }
        }

        // 형이 그대로라 두 목록의 필드 순서가 같다.
        for (usize field = 0; marked && field < now.Size() && field < entry.marks.Size(); ++field) {
            if (entry.marks[field].recorded || !now[field].SameContent(entry.marks[field])) {
                changed = true;
            } else if (!keepSame) {
                capture.DropField(now[field].field);
            }
        }

        if (changed && entry.captureError != ErrorCode::None) {
            Miss(entry.object);
            fail(entry.captureError);
        } else if (changed && capture.IsReadOnly()) {
            // 읽기만 했을 수도 있어 빌릴 때는 막지 못했다.
            fail(ErrorCode::PermissionDenied);
        }
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

uint32 ButtonPressRecorder::ChangedCount() const noexcept {
    uint32 count = 0;
    for (const ObjectCapture& capture : captures_) {
        count += capture.IsEmpty() ? 0 : 1;
    }

    return count;
}

Result<void> ButtonPressRecorder::MarkFields(ObjectHandle object,
                                             Array<FieldMark>& marks) noexcept {
    ObjectRegistry& registry = history_.Registry();
    const ObjectAccessContext& access = history_.Access();
    auto lease = registry.AcquireType(access, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    // 저장과 같은 코드로 써서 견준다. 비교 규칙을 따로 만들지 않는다.
    const ObjectRecordReferences references{.number = &NumberReference, .user = this};
    // 저장할 수 있는 객체가 한도에 걸리지 않게 레벨 저장의 한도를 쓴다.
    ObjectRecordOptions options;
    options.limits = MakeLevelGraphLimits();
    auto record = EncodeObjectRecord(allocator_, registry, access, object, references, options);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    RecordUnitIndex units(allocator_);
    if (auto opened = units.Open(record.Value().View()); !opened) {
        return opened;
    }

    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (!detail::IsCapturedField(field)) {
            continue;
        }

        RecordUnit unit;
        FieldMark mark;
        mark.field = field.id;
        if (auto found = units.Find(Span<const Guid>(&field.id, 1), unit, mark.present); !found) {
            return found;
        }

        if (mark.present) {
            mark.wireType = unit.wireType;
            mark.hash = ContentHasher::Hash(unit.payload);
        }

        if (auto pushed = marks.TryPushBack(mark); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<uint32> ButtonPressRecorder::NumberReference(ObjectHandle target, bool,
                                                    void* user) noexcept {
    HashMap<ObjectHandle, uint32>& numbers = static_cast<ButtonPressRecorder*>(user)->numbers_;
    if (const uint32* number = numbers.Find(target)) {
        return Result<uint32>::Success(*number);
    }

    // 0은 null이다.
    const uint32 next = static_cast<uint32>(numbers.Count()) + 1;
    auto added = numbers.Insert(target, next);
    return added ? Result<uint32>::Success(next) : Result<uint32>::Failure(added.Error());
}

} // namespace rocks::editor
