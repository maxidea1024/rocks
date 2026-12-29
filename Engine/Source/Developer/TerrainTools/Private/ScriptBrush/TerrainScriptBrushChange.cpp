// 스크립트 brush의 필드 쓰기(Docs/Design/Terrain 18.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../World/TerrainEditItems.h"

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushChange.h>
#include <World/EntityRef.h>
#include <World/World.h>

namespace rocks {

namespace {

// 쓰기 콜백이 받는 것이다.
struct ScriptBrushWrite {
    World& world;
    const TerrainScriptBrushChange& change;
    const EntityRef& terrain;
};

// 이미 그 값인 필드의 setter는 아무것도 하지 않는다.
Result<void> ScriptBrushApply(TerrainBrush& brush, const ScriptBrushWrite& write) noexcept {
    const TerrainScriptBrushChange& change = write.change;
    Result<void> applied = Result<void>::Success();
    if (change.terrain) {
        applied = brush.SetTerrain(write.terrain);
    }

    if (applied && change.editLayer) {
        applied = brush.SetEditLayer(*change.editLayer);
    }

    if (applied && change.order) {
        applied = brush.SetOrder(*change.order);
    }

    if (applied && change.marksPlaced) {
        applied = brush.MarkPlaced();
    }

    if (applied && change.isVisible) {
        applied = brush.SetBrushVisible(*change.isVisible);
    }

    if (applied && change.affectsHeight) {
        applied = brush.SetAffectsHeight(*change.affectsHeight);
    }

    if (applied && change.affectsWeights) {
        applied = brush.SetAffectsWeights(*change.affectsWeights);
    }

    if (applied && change.affectsVisibility) {
        applied = brush.SetAffectsVisibility(*change.affectsVisibility);
    }

    return applied;
}

EditWrite ScriptBrushWriteOne(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& write = *static_cast<const ScriptBrushWrite*>(user);
    auto written = write.world.With<TerrainBrush>(
        object, [&](TerrainBrush& brush) noexcept { return ScriptBrushApply(brush, write); });
    // 앞 필드를 쓴 뒤의 실패일 수 있다.
    return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                   : EditWrite{EditWriteState::Partial, true, written.Error()};
}

// 지금 값과 다른 필드를 items에 더한다. 스키마에 없는 이름은 InvalidArgument다.
Result<void> ScriptBrushListChanges(const TerrainBrush& brush,
                                    const TerrainScriptBrushChange& change,
                                    const EntityRef& terrain, TerrainEditItems& items) noexcept {
    bool isKnown = true;
    if (change.terrain && (brush.TerrainRef().entity != terrain.entity ||
                           brush.TerrainRef().subPath.View() != terrain.subPath.View())) {
        isKnown = items.Add<TerrainBrush>("terrain") && isKnown;
    }

    if (change.editLayer && brush.EditLayer() != *change.editLayer) {
        isKnown = items.Add<TerrainBrush>("editLayer") && isKnown;
    }

    if (change.order && brush.Order() != *change.order) {
        isKnown = items.Add<TerrainBrush>("order") && isKnown;
    }

    if (change.marksPlaced && !brush.IsPlaced()) {
        isKnown = items.Add<TerrainBrush>("isPlaced") && isKnown;
    }

    if (change.isVisible && brush.IsBrushVisible() != *change.isVisible) {
        isKnown = items.Add<TerrainBrush>("isBrushVisible") && isKnown;
    }

    if (change.affectsHeight && brush.AffectsHeight() != *change.affectsHeight) {
        isKnown = items.Add<TerrainBrush>("affectHeight") && isKnown;
    }

    if (change.affectsWeights && brush.AffectsWeights() != *change.affectsWeights) {
        isKnown = items.Add<TerrainBrush>("affectWeights") && isKnown;
    }

    if (change.affectsVisibility && brush.AffectsVisibility() != *change.affectsVisibility) {
        isKnown = items.Add<TerrainBrush>("affectVisibility") && isKnown;
    }

    return isKnown ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<void> WriteTerrainScriptBrush(World& world, ObjectHandle brush,
                                     const TerrainScriptBrushChange& change) noexcept {
    EntityRef terrain(TerrainAllocator());
    if (change.terrain && !change.terrain->IsNull()) {
        auto level = world.GetActorLevel(brush);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        // 같은 레벨이면 그 레벨 안의 값이라 레벨을 인스턴스로 넣어도 그 인스턴스의 지형을 가리킨다.
        auto made = world.MakeEntityRef(TerrainAllocator(), *change.terrain, level.Value());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        terrain = Move(made.Value());
    }

    TerrainEditItems items;
    auto listed = world.With<TerrainBrush>(brush, [&](TerrainBrush& value) noexcept {
        return ScriptBrushListChanges(value, change, terrain, items);
    });
    if (!listed || items.View().IsEmpty()) {
        return listed;
    }

    ScriptBrushWrite write{world, change, terrain};
    const EditRequest request{Span<const ObjectHandle>(&brush, 1), items.View(), EditOrigin::Tool};
    auto edited =
        EditObjects(world.Objects(), world.Access(), request, &ScriptBrushWriteOne, &write);
    if (!edited) {
        return Result<void>::Failure(edited.Error());
    }

    if (edited.Value().written == 1) {
        return Result<void>::Success();
    }

    const ErrorCode error = edited.Value().firstError;
    return Result<void>::Failure(error == ErrorCode::None ? ErrorCode::InvalidArgument : error);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
