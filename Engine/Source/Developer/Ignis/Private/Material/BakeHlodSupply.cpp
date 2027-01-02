#include "BakeHlodSupply.h"

#include "BakeContextTable.h"
#include "BakeHlodProgram.h"
#include "BakeMaterialContextSlots.h"
#include "BakeMaterialEvalCommon.h"
#include "BakeSupplyGeometry.h"

#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::bake_hlod_supply {

namespace {

using bake_material::BakeMaterialBatch;
using bake_material::BakeMaterialCorners;
using bake_material::BakeNoScaleAxes;
using bake_material::BakeSupplySample;
using bake_material::BakeSupplyState;

// 삼각형의 앞쪽 단위 벡터다(방향은 IgnisCore BakeTriangleFront와 같다). 넓이가 0이면 위쪽이다.
Vec3d TriangleFront(const BakeSupplyState& state, uint32 lane) noexcept {
    const bake_material::BakeSupplyMesh& mesh = *state.mesh;
    const usize first =
        static_cast<usize>(bake_material::TriangleOf(state, lane)) * BakeMaterialCorners;
    Vec3d corners[BakeMaterialCorners];
    for (uint32 corner = 0; corner < BakeMaterialCorners; ++corner) {
        corners[corner] = state.instance->localToWorld.TransformPoint(
            Vec3d(mesh.positions[mesh.indices[first + corner]]));
    }

    const Vec3d front = Cross(corners[2] - corners[0], corners[1] - corners[0]) *
                        static_cast<double>(state.instance->determinantSign);
    return front.NormalizedOr(Vec3d::UnitZ());
}

// 점에서 카메라 쪽 단위 벡터다: 보이는 쪽의 정점 법선이다. 정규화하지 않으면 굽은 삼각형의
// 가운데에서 짧아져 fresnel이 정면 값이 아니다.
Vec3d CameraVector(const BakeSupplyState& state, const BakeNoScaleAxes& axes,
                   const BakeSupplySample& sample, uint32 lane, double sign) noexcept {
    const Vec3d normal(SurfaceBasis(state, axes, sample).normal);
    const Vec3d unit = normal.NormalizedOr(Vec3d::Zero());
    return (Dot(unit, unit) > 0.0 ? unit : TriangleFront(state, lane)) * sign;
}

} // namespace

} // namespace rocks::bake_hlod_supply

namespace rocks::bake_material {

BakeHlodSupply::BakeHlodSupply(const BakeHlodProgram& program, const BakeMaterialValues& values,
                               const BakeSupplyMesh& mesh, const BakeHlodInstance& instance,
                               const BakeSupplyView& view, double viewDistance) noexcept
    : table_(*program.table), instance_(instance),
      surface_(*program.table, values, mesh, instance.surface, view), viewDistance_(viewDistance),
      isTwoSided_(program.isTwoSided) {
}

void BakeHlodSupply::SetTextures(Span<const bake_texture::BakeTexture* const> textures) noexcept {
    surface_.SetTextures(textures);
}

Result<void> BakeHlodSupply::SetPoints(Span<const BakeSupplyPoint> points) noexcept {
    BakeSupplyPlace place;
    place.pointQuads = points;
    return surface_.SetPlace(place);
}

Result<void> BakeHlodSupply::Extern(const material::IrValue& value,
                                    Span<const BakeMaterialSlot> arguments,
                                    const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept {
    const uint64 index = value.immediate[0];
    if (batch.kind != BakeMaterialBatchKind::PointQuad || index >= table_.Size() ||
        table_.Use() != BakeMaterialUse::Hlod) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BakeContextRule& rule = table_.Rule(static_cast<usize>(index));
    if (rule.source != BakeContextSource::Hlod) {
        return surface_.Extern(value, arguments, batch, out);
    }

    if (batch.laneCount != surface_.State().place.pointQuads.Size() ||
        (rule.perLane && !out.wide)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (out.width != EvalWidth(value.type)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return rule.field == BakeContextField::HlodInstanceCustomData
               ? FillCustomData(arguments, batch, out)
               : Fill(rule.field, value, batch, out);
}

Result<void> BakeHlodSupply::Fill(BakeContextField field, const material::IrValue& value,
                                  const BakeMaterialBatch& batch,
                                  BakeMaterialSlot out) const noexcept {
    using namespace bake_material_context_eval;
    const BakeSupplyState& state = surface_.State();
    const BakeNoScaleAxes axes = NoScaleAxesOf(*state.instance);
    const uint32 lanes = LaneCount(batch, out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const double sign = isTwoSided_ && !state.place.pointQuads[lane].isFront ? -1.0 : 1.0;
        double values[MaxElements] = {};
        switch (field) {
        case BakeContextField::HlodPixelDepth:
            values[0] = viewDistance_;
            break;
        case BakeContextField::HlodInstanceRandom:
            values[0] = static_cast<double>(instance_.random);
            break;
        case BakeContextField::HlodTwoSidedSign:
            values[0] = sign;
            break;
        case BakeContextField::HlodCameraVector:
        case BakeContextField::HlodCameraPosition: {
            BakeSupplySample sample;
            if (!SampleOf(state, batch, lane, sample)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            Vec3d vector = bake_hlod_supply::CameraVector(state, axes, sample, lane, sign);
            if (field == BakeContextField::HlodCameraPosition) {
                const Vec3 local = sample.Evaluate(
                    [&state](uint32 vertex) noexcept { return state.mesh->positions[vertex]; });
                vector = state.instance->localToWorld.TransformPoint(Vec3d(local)) +
                         vector * viewDistance_;
            }

            values[0] = vector.x;
            values[1] = vector.y;
            values[2] = vector.z;
            break;
        }
        default:
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Write(value.type, values, out.Lane(lane));
    }

    return Result<void>::Success();
}

Result<void> BakeHlodSupply::FillCustomData(Span<const BakeMaterialSlot> arguments,
                                            const BakeMaterialBatch& batch,
                                            BakeMaterialSlot out) const noexcept {
    using namespace bake_material_context_eval;
    constexpr usize ArgumentCount = 2;
    if (arguments.Size() != ArgumentCount || arguments[0].width != 1 ||
        arguments[1].width != out.width) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const uint32 lanes = LaneCount(batch, out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        // 성분마다 자기 번호를 본다(UE GetPerInstanceCustomData3Vector).
        const usize first = arguments[0].Lane(lane)[0];
        for (uint32 component = 0; component < out.width; ++component) {
            const usize index = first + component;
            out.Lane(lane)[component] = index < instance_.customData.Size()
                                            ? EvalBits(instance_.customData[index])
                                            : arguments[1].Lane(lane)[component];
        }
    }

    return Result<void>::Success();
}

Span<const float> BakeHlodSupply::Constants() const noexcept {
    return surface_.Constants();
}

Result<void> BakeHlodSupply::Collection(const material::IrValue& value,
                                        BakeMaterialSlot out) noexcept {
    return surface_.Collection(value, out);
}

const bake_texture::BakeTexture* BakeHlodSupply::Texture(uint32 slot) const noexcept {
    return surface_.Texture(slot);
}

} // namespace rocks::bake_material
