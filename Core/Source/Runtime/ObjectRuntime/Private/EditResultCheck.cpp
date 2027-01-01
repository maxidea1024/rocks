#include "EditResultCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Object/ObjectRegistry.h>

namespace rocks::detail {

Result<void> EditResultCheck::AddField(Guid field) noexcept {
    for (const Guid& added : values_.boxFields) {
        if (added == field) {
            return Result<void>::Success();
        }
    }

    for (const Guid& added : values_.referenceFields) {
        if (added == field) {
            return Result<void>::Success();
        }
    }

    auto added = values_.Add(registry_, access_, object_, field);
    if (!added) {
        Log::Error(LogObjectEdit,
                   "Field {Field} of object #{Slot} is not edited because its value before the "
                   "edit cannot be kept ({Error})",
                   field, object_.slot, StringView(ErrorCodeName(added.Error())));
    }

    return added;
}

Result<void> EditResultCheck::Begin(const EditGuard* guard, ObjectHandle object, uint32 objectIndex,
                                    Span<const EditCompanion> companions) noexcept {
    if (guard == nullptr || !guard->ChecksResult(object, items_)) {
        return Result<void>::Success();
    }

    object_ = object;
    for (const EditItem& item : items_) {
        if (auto added = AddField(item.path.steps[0].fieldId); !added) {
            return added;
        }
    }

    for (const EditCompanion& companion : companions) {
        if (companion.objectIndex != objectIndex) {
            continue;
        }

        if (auto added = AddField(companion.field); !added) {
            return added;
        }
    }

    active_ = true;
    return Result<void>::Success();
}

void EditResultCheck::Finish(const EditGuard* guard, EditWrite& written) noexcept {
    if (!active_ || guard == nullptr || written.state == EditWriteState::NotWritten) {
        return;
    }

    // 쓰기가 객체를 없앴으면 물을 것도 되돌릴 것도 없다.
    if (!registry_.AcquireType(access_, object_) || guard->AcceptsResult(object_, items_)) {
        return;
    }

    if (auto restored = Restore(); !restored) {
        Log::Error(LogObjectEdit,
                   "A refused edit of object #{Slot} could not be restored ({Error}); the new "
                   "value stays",
                   object_.slot, StringView(ErrorCodeName(restored.Error())));
        written.error = restored.Error();
        return;
    }

    written.state = EditWriteState::NotWritten;
    written.changed = false;
    if (written.error == ErrorCode::None) {
        written.error = ErrorCode::Unsupported;
    }
}

Result<void> EditResultCheck::Restore() noexcept {
    Allocator& allocator = registry_.ObjectAllocator();
    PreparedSlots prepared(allocator);
    if (auto reserved = prepared.Reserve(values_.boxFields.Size()); !reserved) {
        return reserved;
    }

    UndoReferencePlan plan(allocator);
    if (!values_.referenceFields.IsEmpty()) {
        if (auto reserved = plan.Reserve(values_.referenceFields.Size()); !reserved) {
            return reserved;
        }
    }

    auto swapped = SwapTarget(registry_, access_, object_, values_.boxFields.View(),
                              values_.boxPointers.View(), prepared.Fresh(values_.boxFields.Size()),
                              values_.referenceFields.View(), values_.recordPointers.View(), &plan);
    if (!swapped) {
        return swapped;
    }

    ApplyFields(registry_, access_, object_, values_.boxFields.View());
    ApplyFields(registry_, access_, object_, values_.referenceFields.View());
    return Result<void>::Success();
}

} // namespace rocks::detail

#endif
