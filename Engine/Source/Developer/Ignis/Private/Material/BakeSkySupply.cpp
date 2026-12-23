#include "BakeSkySupply.h"

#include "BakeMaterialEvalCommon.h"
#include "BakeSkyContextEval.h"

#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::bake_material {

BakeSkySupply::BakeSkySupply(const BakeContextTable& table, const BakeMaterialValues& values,
                             const BakeSupplyMesh& mesh, const BakeSupplyInstance& instance,
                             const BakeSupplyView& view, bool isTwoSided) noexcept
    : table_(table), surface_(table, values, mesh, instance, view) {
    place_.isTwoSided = isTwoSided;
}

void BakeSkySupply::SetTextures(Span<const bake_texture::BakeTexture* const> textures) noexcept {
    surface_.SetTextures(textures);
}

void BakeSkySupply::SetCamera(const BakeSkyCamera& camera,
                              const BakeSkyAtmosphere& atmosphere) noexcept {
    place_.camera = &camera;
    place_.atmosphere = &atmosphere;
}

Result<void> BakeSkySupply::SetPoints(Span<const BakeSupplyPoint> points) noexcept {
    BakeSupplyPlace place;
    place.points = points;
    return surface_.SetPlace(place);
}

Result<void> BakeSkySupply::Extern(const material::IrValue& value,
                                   Span<const BakeMaterialSlot> arguments,
                                   const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept {
    const uint64 index = value.immediate[0];
    if (place_.camera == nullptr || batch.kind != BakeMaterialBatchKind::Point ||
        index >= table_.Size() || table_.Use() != BakeMaterialUse::Sky) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BakeContextRule& rule = table_.Rule(static_cast<usize>(index));
    if (rule.source != BakeContextSource::Sky) {
        return surface_.Extern(value, arguments, batch, out);
    }

    if (batch.laneCount == 0 || batch.laneCount > surface_.State().place.points.Size() ||
        (rule.perLane && !out.wide)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (out.width != EvalWidth(value.type)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return FillSky(surface_.State(), place_, rule.field, value, arguments, batch, out);
}

Span<const float> BakeSkySupply::Constants() const noexcept {
    return surface_.Constants();
}

Result<void> BakeSkySupply::Collection(const material::IrValue& value,
                                       BakeMaterialSlot out) noexcept {
    return surface_.Collection(value, out);
}

const bake_texture::BakeTexture* BakeSkySupply::Texture(uint32 slot) const noexcept {
    return surface_.Texture(slot);
}

} // namespace rocks::bake_material
