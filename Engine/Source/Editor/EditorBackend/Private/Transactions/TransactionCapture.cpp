#include "TransactionCapture.h"

#include <Core/Containers/Array.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor::detail {

bool IsCapturedField(const FieldSchema& field) noexcept {
    return !HasFlag(field.flags, FieldFlags::Transient) && !IsEventField(field);
}

Result<void> CaptureField(Allocator& allocator, ObjectRegistry& registry,
                          const ObjectAccessContext& access, ObjectHandle object, Guid field,
                          TransactionField& made) noexcept {
    made.field = field;
    auto box = UniquePtr<DetachedValue>::TryMake(allocator, registry.ObjectAllocator());
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    Result<void> captured = CaptureUndoValue(registry, access, object, field, *box.Value());
    if (captured) {
        made.box = Move(box.Value());
        return captured;
    }

    if (captured.Error() != ErrorCode::Unsupported) {
        return captured;
    }

    auto reference = UniquePtr<UndoReferenceValue>::TryMake(allocator, registry.ObjectAllocator());
    if (!reference) {
        return Result<void>::Failure(reference.Error());
    }

    captured = CaptureUndoReferences(registry, access, object, field, *reference.Value());
    if (captured) {
        made.reference = Move(reference.Value());
    }

    return captured;
}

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

} // namespace rocks::editor::detail
