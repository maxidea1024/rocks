// 선택 영역 붓의 적용(Docs/Design/Terrain 8.9.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainRegionEffect.h"
#include "TerrainRegionRecord.h"
#include "TerrainRegionStep.h"
#include "TerrainToolTarget.h"

#include <Core/Error.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/World/TerrainRegionBrush.h>

namespace rocks {

TerrainRegionEffect::TerrainRegionEffect(TerrainToolTarget& target) noexcept : target_(target) {
}

TerrainRegionEffect::~TerrainRegionEffect() = default;

StringView TerrainRegionEffect::Title() const noexcept {
    return "Terrain Editing: Mask";
}

Result<void> TerrainRegionEffect::Apply(const TerrainBrushInput& input,
                                        TerrainChangeSink& sink) noexcept {
    (void)sink;
    auto evaluated = EvaluateTerrainRegion(target_.GetWorld(), target_.TerrainGuid(), input.values,
                                           input.brush, input.positions, change_);
    if (!evaluated || change_.IsEmpty()) {
        return evaluated;
    }

    TerrainSelection* selection = target_.Selection();
    if (selection == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!record_) {
        auto recorded =
            TerrainRegionStep::Record(target_.History(), target_.GetWorld(), target_.TerrainGuid());
        if (!recorded) {
            return Result<void>::Failure(recorded.Error());
        }

        record_ = recorded.Value();
    }

    const IntVec2 last(change_.rect.max.x - 1, change_.rect.max.y - 1);
    if (auto captured = record_->CaptureRect(*selection, change_.rect.min, last); !captured) {
        return captured;
    }

    return selection->WriteRegion(change_.rect.min, last, change_.values.View());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
