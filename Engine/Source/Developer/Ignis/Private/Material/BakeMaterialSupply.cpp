#include "BakeMaterialSupply.h"

#include "BakeMaterialContextEval.h"
#include "BakeMaterialEvalCommon.h"
#include "BakeSupplyCanvas.h"

#include <MaterialCompiler/MaterialIrValue.h>
#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::bake_material {

BakeMaterialSupply::BakeMaterialSupply(const BakeContextTable& table,
                                       const BakeMaterialValues& values,
                                       const BakeSupplyView& view) noexcept
    : table_(table), values_(values) {
    state_.space = BakeSupplySpace::Material;
    state_.view = &view;
}

BakeMaterialSupply::BakeMaterialSupply(const BakeContextTable& table,
                                       const BakeMaterialValues& values, const BakeSupplyMesh& mesh,
                                       const BakeSupplyInstance& instance,
                                       const BakeSupplyView& view) noexcept
    : table_(table), values_(values) {
    state_.space = BakeSupplySpace::Instance;
    state_.mesh = &mesh;
    state_.instance = &instance;
    state_.view = &view;
}

void BakeMaterialSupply::SetTextures(
    Span<const bake_texture::BakeTexture* const> textures) noexcept {
    textures_ = textures;
}

const bake_texture::BakeTexture* BakeMaterialSupply::Texture(uint32 slot) const noexcept {
    return slot < textures_.Size() ? textures_[slot] : nullptr;
}

bool BakeMaterialSupply::ValidMesh() const noexcept {
    const BakeSupplyMesh& mesh = *state_.mesh;
    const usize count = mesh.positions.Size();
    return mesh.normals.Size() == count && mesh.tangents.Size() == count &&
           mesh.binormalSigns.Size() == count &&
           mesh.texCoords.Size() == count * mesh.texCoordChannels &&
           (mesh.colors.IsEmpty() || mesh.colors.Size() == count);
}

bool BakeMaterialSupply::ValidTriangle(uint32 triangle) const noexcept {
    if (state_.space == BakeSupplySpace::Material) {
        return triangle < BakeCanvasTriangles;
    }

    const BakeSupplyMesh& mesh = *state_.mesh;
    if (triangle >= mesh.indices.Size() / BakeMaterialCorners) {
        return false;
    }

    const usize first = static_cast<usize>(triangle) * BakeMaterialCorners;
    for (uint32 corner = 0; corner < BakeMaterialCorners; ++corner) {
        if (mesh.indices[first + corner] >= mesh.VertexCount()) {
            return false;
        }
    }

    return true;
}

Result<void> BakeMaterialSupply::SetPlace(const BakeSupplyPlace& place) noexcept {
    state_.place = BakeSupplyPlace{};
    const bool instanceSpace = state_.space == BakeSupplySpace::Instance;
    const uint32 kinds = (place.quads.IsEmpty() ? 0u : 1u) + (place.vertices.IsEmpty() ? 0u : 1u) +
                         (place.points.IsEmpty() ? 0u : 1u) +
                         (place.pointQuads.IsEmpty() ? 0u : 1u);
    if (kinds != 1 || state_.view->gridSide == 0 || (instanceSpace && !ValidMesh())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!place.quads.IsEmpty()) {
        // 인스턴스 공간의 격자는 라이트맵 UV로 놓인다. 그 채널이 없으면 격자가 있을 수 없다.
        const bool hasLightmapUv =
            !instanceSpace || state_.mesh->lightmapChannel < state_.mesh->texCoordChannels;
        if (place.quads.Size() != BakeMaterialQuads || !hasLightmapUv) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const BakeSupplyQuad& quad : place.quads) {
            const bool even = quad.texelX % BakeMaterialQuadLanes == 0 &&
                              quad.texelY % BakeMaterialQuadLanes == 0;
            if (!even || !ValidTriangle(quad.triangle)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    } else if (!place.points.IsEmpty()) {
        if (!instanceSpace || place.points.Size() > BakeMaterialLanes) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const BakeSupplyPoint& point : place.points) {
            if (!ValidTriangle(point.triangle)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    } else if (!place.pointQuads.IsEmpty()) {
        if (!instanceSpace || place.pointQuads.Size() != BakeMaterialLanes) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 quad = 0; quad < BakeMaterialQuads; ++quad) {
            const BakeSupplyPoint& first = place.pointQuads[BakeMaterialQuadLane(quad, 0)];
            bool isValid = ValidTriangle(first.triangle);
            for (uint32 texel = 1; texel < BakeMaterialQuadTexels; ++texel) {
                const BakeSupplyPoint& point = place.pointQuads[BakeMaterialQuadLane(quad, texel)];
                isValid =
                    isValid && point.triangle == first.triangle && point.isFront == first.isFront;
            }

            if (!isValid) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    } else {
        if (!instanceSpace || place.vertices.Size() > BakeMaterialLanes) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const uint32 vertex : place.vertices) {
            if (vertex >= state_.mesh->VertexCount()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    state_.place = place;
    return Result<void>::Success();
}

bool BakeMaterialSupply::IsPlaced(const BakeMaterialBatch& batch) const noexcept {
    switch (batch.kind) {
    case BakeMaterialBatchKind::Grid:
        return !state_.place.quads.IsEmpty();
    case BakeMaterialBatchKind::Vertex:
        return state_.place.vertices.Size() >= batch.laneCount;
    case BakeMaterialBatchKind::Point:
        return state_.place.points.Size() >= batch.laneCount;
    case BakeMaterialBatchKind::PointQuad:
        return !state_.place.pointQuads.IsEmpty() && batch.laneCount == BakeMaterialLanes;
    }

    return false;
}

Result<void> BakeMaterialSupply::Extern(const material::IrValue& value,
                                        Span<const BakeMaterialSlot> arguments,
                                        const BakeMaterialBatch& batch,
                                        BakeMaterialSlot out) noexcept {
    const bool placed = IsPlaced(batch);
    const uint64 index = value.immediate[0];
    if (!placed || batch.laneCount == 0 || batch.laneCount > BakeMaterialLanes ||
        index >= table_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BakeContextRule& rule = table_.Rule(static_cast<usize>(index));
    if ((rule.instance && state_.space == BakeSupplySpace::Material) ||
        (rule.perLane && !out.wide)) {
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
    case BakeContextSource::Geometry:
        return FillGeometry(state_, rule.field, value, arguments, batch, out);
    case BakeContextSource::Primitive:
        return FillPrimitive(state_, rule.field, value, arguments, batch, out);
    case BakeContextSource::View:
        return FillView(state_, rule.field, value, batch, out);
    case BakeContextSource::Evaluator:
    case BakeContextSource::Unsupported:
    case BakeContextSource::Cloud:
    case BakeContextSource::Sky:
    case BakeContextSource::Hlod:
        break;
    }

    // 평가기가 채우는 값과 훑기가 막는 값은 공급에 오지 않는다.
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Span<const float> BakeMaterialSupply::Constants() const noexcept {
    return values_.constants.View();
}

Result<void> BakeMaterialSupply::Collection(const material::IrValue& value,
                                            BakeMaterialSlot out) noexcept {
    return FillCollection(values_, value, out);
}

} // namespace rocks::bake_material
