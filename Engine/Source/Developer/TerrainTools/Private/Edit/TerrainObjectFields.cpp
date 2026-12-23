// 객체의 필드 값 옮기기(Docs/Design/Terrain 8.9.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainObjectFields.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Terrain/TerrainAllocator.h>
#include <World/World.h>

namespace rocks {

namespace {

bool ObjectFieldsCarry(const FieldSchema& field) noexcept {
    if (field.kind == FieldKind::Event || HasFlag(field.flags, FieldFlags::Transient)) {
        return false;
    }

    const bool isEdited = field.editor != nullptr && field.editor->exposure == EditExposure::Edit;
    return isEdited || !HasFlag(field.flags, FieldFlags::ReadOnly);
}

} // namespace

Result<void> TerrainCopyObjectFields(World& world, ObjectHandle source,
                                     ObjectHandle target) noexcept {
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    auto lease = registry.AcquireType(access, source);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto other = registry.AcquireType(access, target);
    if (!other) {
        return Result<void>::Failure(other.Error());
    }

    if (!(lease.Value().Id() == other.Value().Id())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    Array<UniquePtr<DetachedValue>> values(TerrainAllocator());
    Array<Guid> fields(TerrainAllocator());
    Array<DetachedValue*> boxes(TerrainAllocator());
    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (!ObjectFieldsCarry(field)) {
            continue;
        }

        auto box =
            UniquePtr<DetachedValue>::TryMake(TerrainAllocator(), registry.ObjectAllocator());
        if (!box) {
            return Result<void>::Failure(box.Error());
        }

        if (auto captured = CaptureUndoValue(registry, access, source, field.id, *box.Value());
            !captured) {
            Log::Error(LogTerrainTools,
                       "Field {Field} of a {Type} object could not be copied: {Error}",
                       StringView(field.name.Data(), field.name.Size()), lease.Value().Name(),
                       ErrorCodeName(captured.Error()));
            return captured;
        }

        if (auto added = fields.TryPushBack(field.id); !added) {
            return added;
        }

        if (auto added = boxes.TryPushBack(box.Value().Get()); !added) {
            return added;
        }

        if (auto added = values.TryPushBack(Move(box.Value())); !added) {
            return added;
        }
    }

    if (fields.IsEmpty()) {
        return Result<void>::Success();
    }

    return AssignDetachedValues(registry, access,
                                UndoTarget{target, fields.View(), boxes.View(), {}, {}});
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
