// 높이를 고치는 붓의 적용(Docs/Design/Terrain 8.9.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSculptEffect.h"
#include "TerrainToolTable.h"
#include "TerrainToolTarget.h"

namespace rocks {

TerrainSculptEffect::TerrainSculptEffect(TerrainToolTarget& target, TerrainSculptTool tool,
                                         TerrainLayerHardnessSource& hardness) noexcept
    : target_(target), tool_(tool), stroke_(tool, target.TerrainGuid(), target.EditLayer()) {
    stroke_.SetHardnessSource(&hardness);
}

StringView TerrainSculptEffect::Title() const noexcept {
    return TerrainSculptTitle(tool_);
}

Result<void> TerrainSculptEffect::Apply(const TerrainBrushInput& input,
                                        TerrainChangeSink& sink) noexcept {
    auto changed = stroke_.Apply(target_.GetWorld(), input.values, input.brush, input.positions,
                                 input.seconds, sink);
    return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
