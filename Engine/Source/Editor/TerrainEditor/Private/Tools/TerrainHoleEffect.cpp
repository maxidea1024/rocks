// 구멍 붓의 적용(Docs/Design/Terrain 8.9.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainHoleEffect.h"
#include "TerrainToolTarget.h"

#include <TerrainEditor/TerrainEditorHoleMasks.h>
#include <TerrainTools/World/TerrainPaintValues.h>

namespace rocks {

TerrainHoleEffect::TerrainHoleEffect(TerrainToolTarget& target,
                                     TerrainEditorHoleMasks& masks) noexcept
    : target_(target), masks_(masks), stroke_(target.TerrainGuid(), target.EditLayer()) {
}

StringView TerrainHoleEffect::Title() const noexcept {
    return "Terrain Editing: Visibility";
}

Result<bool> TerrainHoleEffect::CanApply(const TerrainBrushInput& input) noexcept {
    World& world = target_.GetWorld();
    auto found =
        stroke_.FindComponents(world, input.values, input.brush, input.positions, components_);
    return found ? Result<bool>::Success(masks_.CanShowHoles(world, components_.View()))
                 : Result<bool>::Failure(found.Error());
}

Result<void> TerrainHoleEffect::Apply(const TerrainBrushInput& input,
                                      TerrainChangeSink& sink) noexcept {
    const Result<bool> allowed = CanApply(input);
    if (!allowed) {
        return Result<void>::Failure(allowed.Error());
    }

    if (!allowed.Value()) {
        return Result<void>::Success();
    }

    auto changed = stroke_.Apply(target_.GetWorld(), input.values, input.paint.restriction,
                                 input.brush, input.positions, sink);
    return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
