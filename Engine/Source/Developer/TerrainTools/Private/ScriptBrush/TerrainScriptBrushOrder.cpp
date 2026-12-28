// edit layer에 붙은 스크립트 brush의 차례(Docs/Design/Terrain 18.9절 — UE
// ALandscape::ReorderLayerBrush).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "../World/TerrainEditLayerOpsShared.h"
#include "../World/TerrainWorldNames.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushChange.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushOrder.h>
#include <World/World.h>

namespace rocks {

namespace {

struct OrderedScriptBrush {
    ObjectHandle brush{};
    int32 order = 0;
    // 순서가 같을 때의 차례다.
    Guid key{};
};

bool OrderedScriptBrushLess(const OrderedScriptBrush& left,
                            const OrderedScriptBrush& right) noexcept {
    if (left.order != right.order) {
        return left.order < right.order;
    }

    return left.key.high != right.key.high ? left.key.high < right.key.high
                                           : left.key.low < right.key.low;
}

// brush가 붙은 곳과 그 layer의 상태다.
struct ScriptBrushOrderPlace {
    ObjectHandle terrain{};
    TerrainLayerOpsStack stack;
    Guid layer{};
};

Result<void> ScriptBrushOpenPlace(World& world, ObjectHandle brush,
                                  ScriptBrushOrderPlace& out) noexcept {
    auto terrain = TerrainScriptBrushBinding::FindTerrain(world, brush);
    if (!terrain) {
        return Result<void>::Failure(terrain.Error());
    }

    out.terrain = terrain.Value();
    if (auto read = world.With<TerrainBrush>(
            brush, [&](TerrainBrush& value) noexcept { out.layer = value.EditLayer(); });
        !read) {
        return read;
    }

    return out.terrain.IsNull() ? Result<void>::Failure(ErrorCode::NotFound)
                                : TerrainLayerOpsOpen(world, out.terrain, out.layer, out.stack);
}

} // namespace

Result<void> TerrainScriptBrushOrder::List(World& world, ObjectHandle terrain, const Guid& layer,
                                           Array<ObjectHandle>& out) noexcept {
    out.Clear();
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || terrain.IsNull() || layer == Guid{}) {
        return Result<void>::Success();
    }

    Array<OrderedScriptBrush> found(TerrainAllocator());
    for (const ObjectHandle brush : subsystem->Brushes()) {
        OrderedScriptBrush entry{.brush = brush};
        Guid own;
        if (auto read = world.With<TerrainBrush>(brush,
                                                 [&](TerrainBrush& value) noexcept {
                                                     own = value.EditLayer();
                                                     entry.order = value.Order();
                                                     entry.key = value.BrushKey();
                                                 });
            !read) {
            return read;
        }

        if (own != layer) {
            continue;
        }

        auto owner = TerrainScriptBrushBinding::FindTerrain(world, brush);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        if (owner.Value() != terrain) {
            continue;
        }

        auto ownLevel = world.GetActorLevel(brush);
        auto terrainLevel = world.GetActorLevel(terrain);
        if (!ownLevel || !terrainLevel) {
            return Result<void>::Failure(!ownLevel ? ownLevel.Error() : terrainLevel.Error());
        }

        if (ownLevel.Value() != terrainLevel.Value()) {
            continue;
        }

        if (auto added = found.TryPushBack(entry); !added) {
            return added;
        }
    }

    found.Sort(&OrderedScriptBrushLess);
    if (auto reserved = out.TryReserve(found.Size()); !reserved) {
        return reserved;
    }

    for (const OrderedScriptBrush& entry : found) {
        (void)out.TryPushBack(entry.brush);
    }

    return Result<void>::Success();
}

Result<TerrainEditLayerRefusal> TerrainScriptBrushOrder::CanMove(World& world,
                                                                 ObjectHandle brush) noexcept {
    ScriptBrushOrderPlace place;
    if (auto opened = ScriptBrushOpenPlace(world, brush, place); !opened) {
        return Result<TerrainEditLayerRefusal>::Failure(opened.Error());
    }

    return TerrainLayerOpsLockedRefusal(world, place.stack);
}

Result<bool> TerrainScriptBrushOrder::Move(World& world, ObjectHandle brush, usize index) noexcept {
    ScriptBrushOrderPlace place;
    if (auto opened = ScriptBrushOpenPlace(world, brush, place); !opened) {
        return Result<bool>::Failure(opened.Error());
    }

    auto refusal = TerrainLayerOpsLockedRefusal(world, place.stack);
    if (!refusal) {
        return Result<bool>::Failure(refusal.Error());
    }

    if (refusal.Value() != TerrainEditLayerRefusal::None) {
        return TerrainLayerOpsRefuse(place.stack, place.layer,
                                     "Cannot reorder the brushes of a locked edit layer");
    }

    Array<ObjectHandle> brushes(TerrainAllocator());
    if (auto listed = List(world, place.terrain, place.layer, brushes); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    usize from = brushes.Size();
    for (usize position = 0; position < brushes.Size(); ++position) {
        from = brushes[position] == brush ? position : from;
    }

    // 다른 레벨에 있는 brush는 목록에 없다.
    if (from == brushes.Size()) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    if (index >= brushes.Size()) {
        Log::Error(LogTerrainTools,
                   "The terrain brush '{Brush}' cannot move to {Index}: its edit layer has {Count} "
                   "brushes",
                   TerrainWorldObjectName(world, brush).View(), index, brushes.Size());
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (index == from) {
        return Result<bool>::Success(false);
    }

    (void)brushes.TryRemoveAt(from, 1);
    // 방금 뺀 자리가 있어 할당하지 않는다.
    (void)brushes.TryInsert(brush, index);
    for (usize position = 0; position < brushes.Size(); ++position) {
        TerrainScriptBrushChange change;
        change.order = static_cast<int32>(position);
        if (auto written = WriteTerrainScriptBrush(world, brushes[position], change); !written) {
            Log::Error(LogTerrainTools,
                       "The order of the terrain brush '{Brush}' could not be "
                       "changed: {Error}",
                       TerrainWorldObjectName(world, brushes[position]).View(),
                       ErrorCodeName(written.Error()));
            return Result<bool>::Failure(written.Error());
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
