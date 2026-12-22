#include "BakeMaterialSupply.h"

#include "BakeMaterialContextEval.h"
#include "BakeMaterialEvalCommon.h"
#include "BakeSupplyCanvas.h"

#include <MaterialCompiler/MaterialIrValue.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialDoubleSplit.h>

namespace rocks::bake_material {

// 굽기가 쓰는 subsurface profile 행이다(렌더러 render::DefaultSubsurfaceProfileRow와 같은 값 —
// RenderSubsurfaceProfileTable.h. Ignis는 렌더러 모듈에 기대지 않는다).
constexpr uint32 BakeSubsurfaceProfileRow = 0;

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
    if (place.quads.IsEmpty() == place.vertices.IsEmpty() || state_.view->gridSide == 0 ||
        (instanceSpace && !ValidMesh())) {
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

Result<void> BakeMaterialSupply::Extern(const material::IrValue& value,
                                        Span<const BakeMaterialSlot> arguments,
                                        const BakeMaterialBatch& batch,
                                        BakeMaterialSlot out) noexcept {
    const bool grid = batch.kind == BakeMaterialBatchKind::Grid;
    const bool placed =
        grid ? !state_.place.quads.IsEmpty() : state_.place.vertices.Size() >= batch.laneCount;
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
        break;
    }

    // 평가기가 채우는 값과 훑기가 막는 값은 공급에 오지 않는다.
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> BakeMaterialSupply::Parameter(const material::IrValue& value,
                                           BakeMaterialSlot out) noexcept {
    // 즉시값 [3]은 번역 파라미터 번호다(IrModule::Parameters 순).
    const uint64 parameter = value.immediate[3];
    if (parameter >= values_.parameterLinks.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 entry = values_.parameterLinks[static_cast<usize>(parameter)];
    if (entry >= values_.parameters.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (out.width != EvalWidth(value.type)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // 성분 규칙은 런타임 상수 프로그램의 Parameter 명령과 같다(MaterialRuntime.cpp Compute).
    const material::MaterialParameterInfo& info = values_.parameters[entry];
    uint32* words = out.Lane(0);
    for (uint32 component = 0; component < value.type.components; ++component) {
        if (value.type.scalar == material::IrScalar::Double) {
            const material::MaterialDoubleParts parts =
                material::SplitMaterialDouble(info.defaults[component]);
            words[component * EvalDoubleWords] = EvalBits(parts.tile);
            words[component * EvalDoubleWords + 1] = EvalBits(parts.offset);
        } else {
            words[component] = EvalBits(static_cast<float>(info.defaults[component]));
        }
    }

    return Result<void>::Success();
}

Result<void> BakeMaterialSupply::Collection(const material::IrValue& value,
                                            BakeMaterialSlot out) noexcept {
    if (out.width != EvalWidth(value.type)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const Guid asset{value.immediate[0], value.immediate[1]};
    const uint64 index = value.immediate[2];
    for (const BakeMaterialCollection& collection : values_.collections) {
        if (!(collection.asset == asset)) {
            continue;
        }

        if (index >= collection.vectorCount) {
            break;
        }

        const Vec4& vector =
            values_.collectionVectors[collection.firstVector + static_cast<usize>(index)];
        const float components[] = {vector.x, vector.y, vector.z, vector.w};
        uint32* words = out.Lane(0);
        for (uint32 component = 0; component < value.type.components; ++component) {
            words[component] = EvalBits(components[component]);
        }

        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> BakeMaterialSupply::SubsurfaceProfile(const material::IrValue&, uint32& row) noexcept {
    row = BakeSubsurfaceProfileRow;
    return Result<void>::Success();
}

} // namespace rocks::bake_material
