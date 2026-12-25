#include "TransactionCapture.h"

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

} // namespace rocks::editor::detail
