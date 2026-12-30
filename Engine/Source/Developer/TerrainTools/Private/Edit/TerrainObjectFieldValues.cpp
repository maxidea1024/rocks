// 객체에서 떠 둔 필드 값(Docs/Design/Terrain 8.9.8절, 9.8.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainObjectFieldValues.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <World/World.h>

namespace rocks {

namespace {

bool ObjectFieldsCarry(const FieldSchema& field, TerrainObjectFieldValues::Fields which) noexcept {
    if (field.kind == FieldKind::Event || HasFlag(field.flags, FieldFlags::Transient)) {
        return false;
    }

    const bool isEdited = field.editor != nullptr && field.editor->exposure == EditExposure::Edit;
    return isEdited || (which == TerrainObjectFieldValues::Fields::Saved &&
                        !HasFlag(field.flags, FieldFlags::ReadOnly));
}

} // namespace

Result<void> TerrainObjectFieldValues::Capture(World& world, ObjectHandle source,
                                               Fields which) noexcept {
    fields_.Clear();
    values_.Clear();
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    auto lease = registry.AcquireType(access, source);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    type_ = lease.Value().Id();
    const auto fail = [this](ErrorCode error) noexcept {
        fields_.Clear();
        values_.Clear();
        return Result<void>::Failure(error);
    };
    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (!ObjectFieldsCarry(field, which)) {
            continue;
        }

        auto box =
            UniquePtr<DetachedValue>::TryMake(TerrainAllocator(), registry.ObjectAllocator());
        if (!box) {
            return fail(box.Error());
        }

        if (auto captured = CaptureUndoValue(registry, access, source, field.id, *box.Value());
            !captured) {
            Log::Error(LogTerrainTools,
                       "Field {Field} of a {Type} object could not be copied: {Error}",
                       StringView(field.name.Data(), field.name.Size()), lease.Value().Name(),
                       ErrorCodeName(captured.Error()));
            return fail(captured.Error());
        }

        if (auto added = fields_.TryPushBack(field.id); !added) {
            return fail(added.Error());
        }

        if (auto added = values_.TryPushBack(Move(box.Value())); !added) {
            return fail(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainObjectFieldValues::Apply(World& world, ObjectHandle target) const noexcept {
    if (fields_.IsEmpty()) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    auto lease = registry.AcquireType(access, target);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    if (!(lease.Value().Id() == type_)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    Array<DetachedValue*> boxes(TerrainAllocator());
    if (auto reserved = boxes.TryReserve(values_.Size()); !reserved) {
        return reserved;
    }

    for (const UniquePtr<DetachedValue>& value : values_) {
        (void)boxes.TryPushBack(value.Get());
    }

    return AssignDetachedValues(registry, access,
                                UndoTarget{target, fields_.View(), boxes.View(), {}, {}});
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
