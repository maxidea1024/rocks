// 지형에 저장하는 칠 layer 목록의 보이는 차례(Docs/Design/Terrain 8.10.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainTargetLayerOrderKeep.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <World/World.h>

namespace rocks {

namespace {

// 이 조작이 바꾸는 필드들이다.
constexpr StringView LayerOrderFields[] = {"targetLayerOrder", "isTargetLayerOrderDescending",
                                           "targetLayerCustomOrder"};
constexpr usize LayerOrderFieldCount = sizeof(LayerOrderFields) / sizeof(LayerOrderFields[0]);

// 필드의 id다. 이름이 스키마에 없으면 0이다.
Guid LayerOrderField(StringView name) noexcept {
    for (const FieldSchema& schema : GeneratedType<Terrain>::Schema().fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == name) {
            return schema.id;
        }
    }

    return Guid{};
}

bool LayerOrderIsSame(const Array<Name>& left, const Array<Name>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

struct LayerOrderWrite {
    World* world = nullptr;
    const TerrainTargetLayerOrdering* ordering = nullptr;
};

EditWrite LayerOrderWriteFields(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& change = *static_cast<const LayerOrderWrite*>(user);
    EditWrite result;
    auto written =
        change.world->With<Terrain>(object, [&](Terrain& owner) noexcept -> Result<void> {
            // 이름을 먼저 옮긴다. 실패하면 아무것도 바뀌지 않는다.
            Array<Name> names(owner.targetLayerCustomOrder.GetAllocator());
            if (auto copied = names.TryAppend(change.ordering->names.View()); !copied) {
                return copied;
            }

            owner.targetLayerCustomOrder = Move(names);
            owner.targetLayerOrder = change.ordering->order;
            owner.isTargetLayerOrderDescending = change.ordering->isDescending;
            return Result<void>::Success();
        });
    if (!written) {
        result.error = written.Error();
        return result;
    }

    result.state = EditWriteState::Written;
    result.changed = true;
    return result;
}

} // namespace

Result<void> ReadTerrainTargetLayerOrdering(World& world, ObjectHandle terrain,
                                            TerrainTargetLayerOrdering& out) noexcept {
    return world.With<Terrain>(terrain, [&](Terrain& owner) noexcept -> Result<void> {
        out.names.Clear();
        if (auto copied = out.names.TryAppend(owner.targetLayerCustomOrder.View()); !copied) {
            return copied;
        }

        out.order = owner.targetLayerOrder;
        out.isDescending = owner.isTargetLayerOrderDescending;
        return Result<void>::Success();
    });
}

Result<bool> SetTerrainTargetLayerOrdering(World& world, ObjectHandle terrain,
                                           const TerrainTargetLayerOrdering& ordering) noexcept {
    TerrainTargetLayerOrdering current;
    if (auto read = ReadTerrainTargetLayerOrdering(world, terrain, current); !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (current.order == ordering.order && current.isDescending == ordering.isDescending &&
        LayerOrderIsSame(current.names, ordering.names)) {
        return Result<bool>::Success(false);
    }

    PathStep steps[LayerOrderFieldCount];
    EditItem items[LayerOrderFieldCount];
    for (usize index = 0; index < LayerOrderFieldCount; ++index) {
        steps[index].fieldId = LayerOrderField(LayerOrderFields[index]);
        items[index] = {PropertyPath{Span<const PathStep>(&steps[index], 1)},
                        EditChangeKind::Committed};
    }

    LayerOrderWrite write{.world = &world, .ordering = &ordering};
    const ObjectHandle objects[] = {terrain};
    const EditRequest request{.objects = Span<const ObjectHandle>(objects),
                              .items = Span<const EditItem>(items),
                              .origin = EditOrigin::Tool};
    auto edited =
        EditObjects(world.Objects(), world.Access(), request, &LayerOrderWriteFields, &write);
    if (edited && edited.Value().failed == 0 && edited.Value().partial == 0) {
        return Result<bool>::Success(true);
    }

    const ErrorCode error = edited ? edited.Value().firstError : edited.Error();
    Log::Error(LogTerrainTools,
               "The display order of the target layers could not be changed: {Error}",
               ErrorCodeName(error));
    return Result<bool>::Failure(error);
}

Result<void> ReplaceTerrainTargetLayerOrdered(World& world, ObjectHandle terrain, Name from,
                                              Name to) noexcept {
    TerrainTargetLayerOrdering ordering;
    if (auto read = ReadTerrainTargetLayerOrdering(world, terrain, ordering); !read) {
        return read;
    }

    for (usize index = 0; index < ordering.names.Size(); ++index) {
        if (ordering.names[index] != from) {
            continue;
        }

        if (to.IsNone()) {
            if (auto removed = ordering.names.TryRemoveAt(index); !removed) {
                return removed;
            }
        } else {
            ordering.names[index] = to;
        }

        auto changed = SetTerrainTargetLayerOrdering(world, terrain, ordering);
        return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
