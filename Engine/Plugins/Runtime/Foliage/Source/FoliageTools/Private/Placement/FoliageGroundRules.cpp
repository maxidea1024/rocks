// 닿은 면의 색과 지형 layer의 규칙(Docs/Design/Foliage 9.5절).
#include "FoliageGroundRules.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/RandomStream.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Surface/FoliageSurfaceHit.h>
#include <FoliageTools/Surface/FoliageTerrainWeights.h>
#include <FoliageTools/Surface/FoliageVertexColors.h>

namespace rocks {

Result<bool> AcceptsFoliageColor(const FoliagePaintType& type, FoliageVertexColors& colors,
                                 const FoliageSurfaceHit& hit) noexcept {
    using Out = Result<bool>;
    const FoliagePlacementRules& rules = type.Rules();
    if (!rules.UsesVertexColor()) {
        return Out::Success(true);
    }

    auto color = colors.ColorAt(hit);
    if (!color) {
        return Out::Failure(color.Error());
    }

    return Out::Success(!color.Value() || rules.AcceptsVertexColor(*color.Value()));
}

Result<bool> AcceptsFoliageLayers(const FoliagePaintType& type, FoliageTerrainWeights& weights,
                                  const FoliageSurfaceHit& hit, RandomStream& random,
                                  usize& bucket) noexcept {
    using Out = Result<bool>;
    const FoliagePlacementRules& rules = type.Rules();
    bucket = FoliagePlacementRules::WeightBucketCount - 1;
    if (!rules.InclusionLayers().IsEmpty()) {
        auto weight = weights.Largest(hit, rules.InclusionLayers());
        if (!weight) {
            return Out::Failure(weight.Error());
        }

        if (weight.Value()) {
            if (!rules.AcceptsInclusionWeight(*weight.Value(), random)) {
                return Out::Success(false);
            }

            bucket = FoliagePlacementRules::WeightBucket(*weight.Value());
        }
    }

    if (!rules.ExclusionLayers().IsEmpty()) {
        auto weight = weights.Largest(hit, rules.ExclusionLayers());
        if (!weight) {
            return Out::Failure(weight.Error());
        }

        if (weight.Value() && !rules.AcceptsExclusionWeight(*weight.Value())) {
            return Out::Success(false);
        }
    }

    return Out::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
