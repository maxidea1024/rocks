#include "BakeSkyEmission.h"

#include "BakeMaterialEvalCommon.h"
#include "BakeSkySupply.h"

#include <Core/Math/MathUtility.h>

namespace rocks::bake_material {

namespace BakeSkyEmission_cpp {

constexpr uint32 ColorComponents = 3;

// UE MaterialMaxEmissiveValue다(R/SceneRendering.cpp:1108).
constexpr double MaxEmission = 32256.0;

double ClampEmission(float value) noexcept {
    return value > 0.0f ? math::Min(static_cast<double>(value), MaxEmission) : 0.0;
}

} // namespace BakeSkyEmission_cpp

BakeSkyEmission::BakeSkyEmission(Allocator& allocator, const BakeSkyProgram& program) noexcept
    : program_(program), evaluator_(allocator) {
}

Result<void> BakeSkyEmission::Prepare() noexcept {
    if (program_.emissive == material::NoIrValue) {
        return Result<void>::Success();
    }

    return evaluator_.Prepare(*program_.module,
                              Span<const material::IrValueId>(&program_.emissive, 1),
                              *program_.table, program_.options);
}

Result<void> BakeSkyEmission::Evaluate(const BakeSkyEmissionInput& input,
                                       Span<Vec3d> out) noexcept {
    using namespace BakeSkyEmission_cpp;
    const usize count = input.points.Size();
    if (count == 0 || count > BakeMaterialLanes || out.Size() != count ||
        input.barycentrics.Size() != count * BakeMaterialBarycentrics) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (program_.emissive == material::NoIrValue) {
        for (Vec3d& value : out) {
            value = Vec3d();
        }

        return Result<void>::Success();
    }

    BakeSkySupply supply(*program_.table, *program_.values, *input.mesh, *input.instance,
                         program_.view, program_.isTwoSided);
    supply.SetTextures(program_.textures);
    supply.SetCamera(*input.camera, *input.atmosphere);
    if (auto placed = supply.SetPoints(input.points); !placed) {
        return placed;
    }

    BakeMaterialBatch batch;
    batch.kind = BakeMaterialBatchKind::Point;
    batch.laneCount = static_cast<uint32>(count);
    batch.barycentrics = input.barycentrics.Data();
    if (auto evaluated = evaluator_.Evaluate(batch, supply); !evaluated) {
        return evaluated;
    }

    const BakeMaterialSlot slot = evaluator_.Slot(program_.emissive);
    if (slot.words == nullptr || slot.width != ColorComponents) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    for (uint32 lane = 0; lane < count; ++lane) {
        const uint32* words = slot.Lane(lane);
        out[lane] = Vec3d(ClampEmission(EvalFloat(words[0])), ClampEmission(EvalFloat(words[1])),
                          ClampEmission(EvalFloat(words[2])));
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
