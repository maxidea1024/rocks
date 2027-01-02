#include "BakeCloudSupply.h"

#include "BakeCloudContextEval.h"
#include "BakeMaterialContextEval.h"
#include "BakeMaterialEvalCommon.h"
#include "BakeSupplyState.h"

#include <MaterialCompiler/MaterialIrValue.h>
#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::bake_material {

BakeCloudSupply::BakeCloudSupply(const BakeContextTable& table, const BakeMaterialValues& values,
                                 const BakeSupplyView& view, const Vec3d& cameraCm) noexcept
    : table_(table), values_(values), view_(view) {
    place_.cameraCm = cameraCm;
}

void BakeCloudSupply::SetTextures(Span<const bake_texture::BakeTexture* const> textures) noexcept {
    textures_ = textures;
}

void BakeCloudSupply::SetPoints(Span<const render::VolumetricCloudMediumPoint> points,
                                Span<const Vec4> conservativeDensity) noexcept {
    place_.points = points;
    place_.conservativeDensity = conservativeDensity;
}

Result<void> BakeCloudSupply::Extern(const material::IrValue& value,
                                     Span<const BakeMaterialSlot> arguments,
                                     const BakeMaterialBatch& batch,
                                     BakeMaterialSlot out) noexcept {
    const uint64 index = value.immediate[0];
    const bool densityFits = place_.conservativeDensity.IsEmpty() ||
                             place_.conservativeDensity.Size() == place_.points.Size();
    if (batch.kind != BakeMaterialBatchKind::Vertex || batch.laneCount == 0 ||
        batch.laneCount > place_.points.Size() || !densityFits || index >= table_.Size() ||
        table_.Use() != BakeMaterialUse::Cloud) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BakeContextRule& rule = table_.Rule(static_cast<usize>(index));
    if (rule.perLane && !out.wide) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (out.width != EvalWidth(value.type)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    switch (rule.source) {
    case BakeContextSource::TypeDefault:
        return FillTypeDefault(material::MaterialContextValues()[static_cast<usize>(index)], value,
                               arguments, batch, out);
    case BakeContextSource::Constant:
        FillConstant(rule, value, batch, out);
        return Result<void>::Success();
    case BakeContextSource::PassThrough:
        return FillArgument(value, arguments, 0, batch, out);
    case BakeContextSource::View: {
        // 화면 자리는 표본점에 없다. 정점 묶음의 view 값(한 변 1)이다.
        BakeSupplyState state;
        state.view = &view_;
        return FillView(state, rule.field, value, batch, out);
    }
    case BakeContextSource::Cloud:
        return FillCloud(place_, rule.field, value, arguments, batch, out);
    case BakeContextSource::Geometry:
    case BakeContextSource::Primitive:
    case BakeContextSource::Evaluator:
    case BakeContextSource::Unsupported:
    case BakeContextSource::Sky:
    case BakeContextSource::Hlod:
        break;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Span<const float> BakeCloudSupply::Constants() const noexcept {
    return values_.constants.View();
}

Result<void> BakeCloudSupply::Collection(const material::IrValue& value,
                                         BakeMaterialSlot out) noexcept {
    return FillCollection(values_, value, out);
}

const bake_texture::BakeTexture* BakeCloudSupply::Texture(uint32 slot) const noexcept {
    return slot < textures_.Size() ? textures_[slot] : nullptr;
}

} // namespace rocks::bake_material
