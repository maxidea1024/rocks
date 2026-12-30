// 스크립트 brush의 저장되는 값의 해시(Docs/Design/Terrain 18.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushHashing.h"
#include "TerrainBrushStateRecord.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

namespace {

// TerrainBrush가 물려받거나 스스로 가진 필드다.
Result<Array<Guid>> BrushBaseFields(World& world) noexcept {
    using FieldsResult = Result<Array<Guid>>;
    auto base = world.Objects().Types().Acquire(ObjectTypeIdOf<TerrainBrush>());
    if (!base) {
        return FieldsResult::Failure(base.Error());
    }

    Array<Guid> fields(TerrainAllocator());
    for (const FieldSchema& field : base.Value().Schema().fields) {
        if (auto added = fields.TryPushBack(field.id); !added) {
            return FieldsResult::Failure(added.Error());
        }
    }

    return FieldsResult::Success(Move(fields));
}

} // namespace

Result<uint32> TerrainBrushStateRecord::NumberOf(ObjectHandle target, bool, void* user) noexcept {
    Array<ObjectHandle>& objects = *static_cast<Array<ObjectHandle>*>(user);
    for (usize index = 0; index < objects.Size(); ++index) {
        if (objects[index] == target) {
            return Result<uint32>::Success(static_cast<uint32>(index + 1));
        }
    }

    auto added = objects.TryPushBack(target);
    return added ? Result<uint32>::Success(static_cast<uint32>(objects.Size()))
                 : Result<uint32>::Failure(added.Error());
}

Result<bool> TerrainBrushStateRecord::IsInside(ObjectHandle object,
                                               ObjectHandle brush) const noexcept {
    while (!object.IsNull() && object != brush) {
        auto outer = world_.Objects().GetOuter(world_.Access(), object);
        if (!outer) {
            return Result<bool>::Failure(outer.Error());
        }

        object = outer.Value();
    }

    return Result<bool>::Success(object == brush);
}

Result<void> TerrainBrushStateRecord::AddValues(ObjectHandle object, Span<const Guid> skipped,
                                                ContentHasher& hasher) noexcept {
    ObjectRecordReferences references;
    references.number = &TerrainBrushStateRecord::NumberOf;
    references.user = &objects_;
    ObjectRecordOptions options;
    options.skipFields = skipped;
    auto record = EncodeObjectRecord(TerrainAllocator(), world_.Objects(), world_.Access(), object,
                                     references, options);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    AddTerrainBrushHash(hasher, static_cast<uint64>(record.Value().Size()));
    hasher.Update(record.Value().View());
    return Result<void>::Success();
}

Result<void> TerrainBrushStateRecord::AddIdentity(ObjectHandle object,
                                                  ContentHasher& hasher) const noexcept {
    String name(TerrainAllocator());
    while (!object.IsNull()) {
        // Actor의 GUID는 레벨을 다시 열어도, 이름을 바꿔도 같다.
        auto entity =
            world_.With<Actor>(object, [](Actor& actor) noexcept { return actor.GetEntityGuid(); });
        if (entity) {
            AddTerrainBrushHash(hasher, entity.Value());
            return Result<void>::Success();
        }

        if (auto named = world_.Objects().GetName(world_.Access(), object, name); !named) {
            return named;
        }

        AddTerrainBrushHash(hasher, name.View());
        auto outer = world_.Objects().GetOuter(world_.Access(), object);
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        object = outer.Value();
    }

    return Result<void>::Success();
}

Result<void> TerrainBrushStateRecord::Add(ObjectHandle brush, ContentHasher& hasher) noexcept {
    objects_.Clear();
    if (auto added = objects_.TryPushBack(brush); !added) {
        return added;
    }

    ErrorCode failure = ErrorCode::None;
    auto listed = world_.With<Actor>(brush, [&](Actor& actor) noexcept {
        if (auto added = objects_.TryAppend(actor.Components()); !added) {
            failure = added.Error();
        }
    });
    if (!listed || failure != ErrorCode::None) {
        return Result<void>::Failure(!listed ? listed.Error() : failure);
    }

    auto baseFields = BrushBaseFields(world_);
    if (!baseFields) {
        return Result<void>::Failure(baseFields.Error());
    }

    // 값을 넣는 동안 가리키는 객체가 뒤에 더 붙는다.
    for (usize index = 0; index < objects_.Size(); ++index) {
        const ObjectHandle object = objects_[index];
        auto inside = IsInside(object, brush);
        if (!inside) {
            return Result<void>::Failure(inside.Error());
        }

        const Span<const Guid> skipped =
            index == 0 ? baseFields.Value().View() : Span<const Guid>();
        auto added =
            inside.Value() ? AddValues(object, skipped, hasher) : AddIdentity(object, hasher);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
