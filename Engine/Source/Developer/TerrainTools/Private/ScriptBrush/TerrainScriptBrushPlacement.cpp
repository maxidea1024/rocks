// 새 스크립트 brush의 처음 설정(Docs/Design/Terrain 18.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "../World/TerrainWorldNames.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/EditorScriptScope.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushChange.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushPlacement.h>
#include <World/World.h>

namespace rocks {

namespace {

// 새로 생긴 brush다.
struct CreatedScriptBrush {
    ObjectHandle brush{};
    // 만든 순서다.
    usize index = 0;
    // 원본의 순서다.
    int32 order = 0;
    bool isCopy = false;
};

// 처음 놓인 것을 만든 순서로, 그다음 복사본을 원래 순서로 둔다.
bool CreatedScriptBrushLess(const CreatedScriptBrush& left,
                            const CreatedScriptBrush& right) noexcept {
    if (left.isCopy != right.isCopy) {
        return !left.isCopy;
    }

    if (left.isCopy && left.order != right.order) {
        return left.order < right.order;
    }

    return left.index < right.index;
}

Result<void> ScriptBrushCollectCreated(World& world, const TerrainWorldSubsystem& subsystem,
                                       Span<const ObjectHandle> created,
                                       Array<CreatedScriptBrush>& out) noexcept {
    // 등록된 brush만 살아 있고 저장되는 brush다.
    const Span<const ObjectHandle> registered = subsystem.Brushes();
    for (usize index = 0; index < created.Size(); ++index) {
        bool isBrush = false;
        for (const ObjectHandle brush : registered) {
            isBrush = isBrush || brush == created[index];
        }

        if (!isBrush) {
            continue;
        }

        CreatedScriptBrush entry{.brush = created[index], .index = index};
        if (auto read = world.With<TerrainBrush>(created[index],
                                                 [&](TerrainBrush& brush) noexcept {
                                                     entry.order = brush.Order();
                                                     entry.isCopy = brush.IsPlaced();
                                                 });
            !read) {
            return read;
        }

        if (auto added = out.TryPushBack(entry); !added) {
            return added;
        }
    }

    out.Sort(&CreatedScriptBrushLess);
    return Result<void>::Success();
}

// brush를 place에 붙인다. 붙일 수 없는 것은 실패가 아니다.
Result<void> ScriptBrushBindCreated(World& world, ObjectHandle brush,
                                    const TerrainScriptBrushPlace& place) noexcept {
    auto bound = TerrainScriptBrushBinding::Bind(world, brush, place);
    if (!bound) {
        return Result<void>::Failure(bound.Error());
    }

    switch (bound.Value()) {
    case TerrainScriptBrushProblem::None:
        break;
    case TerrainScriptBrushProblem::TerrainMissing:
        Log::Warning(LogTerrainTools,
                     "The new terrain brush '{Brush}' does nothing: its level has no terrain. "
                     "Assign it to a terrain edit layer after creating one",
                     TerrainWorldObjectName(world, brush).View());
        break;
    default:
        Log::Warning(LogTerrainTools,
                     "The new terrain brush '{Brush}' was not assigned to an edit layer: {Reason}",
                     TerrainWorldObjectName(world, brush).View(),
                     TerrainScriptBrushProblemReason(bound.Value()));
        break;
    }

    return Result<void>::Success();
}

Result<void> ScriptBrushPlaceNew(World& world, ObjectHandle brush,
                                 const TerrainScriptBrushPlace& place) noexcept {
    bool affectsAnything = false;
    ErrorCode scriptError = ErrorCode::None;
    {
        EditorScriptScope scripts(world.Objects());
        if (auto called = world.With<TerrainBrush>(brush,
                                                   [&](TerrainBrush& value) noexcept {
                                                       auto placed = value.CallPlaced();
                                                       scriptError = placed ? ErrorCode::None
                                                                            : placed.Error();
                                                       affectsAnything = value.AffectsAnything();
                                                   });
            !called) {
            return called;
        }
    }

    // 스크립트의 fault는 까닭과 함께 이미 로그에 있다.
    if (scriptError != ErrorCode::None) {
        Log::Warning(LogTerrainTools,
                     "The new terrain brush '{Brush}' keeps its default settings where its "
                     "placement function did not finish: {Error}",
                     TerrainWorldObjectName(world, brush).View(), ErrorCodeName(scriptError));
    }

    if (!affectsAnything) {
        Log::Warning(LogTerrainTools,
                     "The new terrain brush '{Brush}' changes nothing: turn on the height, the "
                     "weights of at least one paint layer, or the visibility",
                     TerrainWorldObjectName(world, brush).View());
    }

    if (auto bound = ScriptBrushBindCreated(world, brush, place); !bound) {
        return bound;
    }

    TerrainScriptBrushChange change;
    change.marksPlaced = true;
    return WriteTerrainScriptBrush(world, brush, change);
}

Result<void> ScriptBrushPlaceCopy(World& world, ObjectHandle brush) noexcept {
    bool isAssigned = false;
    TerrainScriptBrushPlace original;
    if (auto read = world.With<TerrainBrush>(brush,
                                             [&](TerrainBrush& value) noexcept {
                                                 original.layer = value.EditLayer();
                                                 isAssigned = !value.TerrainRef().IsNull() &&
                                                              original.layer != Guid{};
                                             });
        !read || !isAssigned) {
        return read;
    }

    auto terrain = TerrainScriptBrushBinding::FindTerrain(world, brush);
    if (!terrain) {
        return Result<void>::Failure(terrain.Error());
    }

    if (!terrain.Value().IsNull()) {
        original.terrain = terrain.Value();
        auto bound = TerrainScriptBrushBinding::Bind(world, brush, original);
        if (!bound) {
            return Result<void>::Failure(bound.Error());
        }

        if (bound.Value() == TerrainScriptBrushProblem::None) {
            return Result<void>::Success();
        }
    }

    return ScriptBrushBindCreated(world, brush, {});
}

} // namespace

Result<usize>
TerrainScriptBrushPlacement::PlaceCreated(World& world, Span<const ObjectHandle> created,
                                          const TerrainScriptBrushPlace& place) noexcept {
    using PlaceResult = Result<usize>;
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || subsystem->Brushes().IsEmpty() || created.IsEmpty()) {
        return PlaceResult::Success(0);
    }

    Array<CreatedScriptBrush> brushes(TerrainAllocator());
    if (auto collected = ScriptBrushCollectCreated(world, *subsystem, created, brushes);
        !collected) {
        Log::Error(LogTerrainTools, "The new terrain brushes could not be listed: {Error}",
                   ErrorCodeName(collected.Error()));
        return PlaceResult::Failure(collected.Error());
    }

    usize count = 0;
    ErrorCode first = ErrorCode::None;
    for (const CreatedScriptBrush& entry : brushes) {
        auto placed = entry.isCopy ? ScriptBrushPlaceCopy(world, entry.brush)
                                   : ScriptBrushPlaceNew(world, entry.brush, place);
        if (placed) {
            ++count;
            continue;
        }

        Log::Error(LogTerrainTools, "The new terrain brush '{Brush}' could not be set up: {Error}",
                   TerrainWorldObjectName(world, entry.brush).View(),
                   ErrorCodeName(placed.Error()));
        first = first == ErrorCode::None ? placed.Error() : first;
    }

    return first == ErrorCode::None ? PlaceResult::Success(count) : PlaceResult::Failure(first);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
