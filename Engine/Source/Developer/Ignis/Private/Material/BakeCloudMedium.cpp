#include "BakeCloudMedium.h"

#include "BakeMaterialEvalCommon.h"

namespace rocks::bake_cloud_medium {

namespace {

using bake_material::BakeCloudOutputs;
using bake_material::BakeMaterialEvaluator;
using bake_material::BakeMaterialLanes;
using bake_material::BakeMaterialSlot;
using render::VolumetricCloudMediumPoint;
using render::VolumetricCloudMediumUse;
using render::VolumetricCloudMediumValue;

// 소멸·albedo·발광·AO와 고급 출력이다.
constexpr uint32 MaxFullRoots = 4 + BakeCloudOutputs;

static_assert(render::VolumetricCloudMedium::MaxPoints == BakeMaterialLanes);

double SlotScalar(const BakeMaterialEvaluator& evaluator, material::IrValueId root, uint32 lane,
                  double fallback) noexcept {
    const BakeMaterialSlot slot = evaluator.Slot(root);
    return slot.words == nullptr ? fallback : bake_material::EvalFloat(slot.Lane(lane)[0]);
}

Vec3d SlotColor(const BakeMaterialEvaluator& evaluator, material::IrValueId root, uint32 lane,
                const Vec3d& fallback) noexcept {
    const BakeMaterialSlot slot = evaluator.Slot(root);
    if (slot.words == nullptr) {
        return fallback;
    }

    const uint32* words = slot.Lane(lane);
    return Vec3d(bake_material::EvalFloat(words[0]), bake_material::EvalFloat(words[1]),
                 bake_material::EvalFloat(words[2]));
}

} // namespace

} // namespace rocks::bake_cloud_medium

namespace rocks::bake_material {

BakeCloudMedium::BakeCloudMedium(Allocator& allocator, const BakeCloudProgram& program) noexcept
    : program_(program), supply_(*program.table, *program.values, program.view, program.cameraCm),
      density_(allocator), extinction_(allocator), full_(allocator) {
    supply_.SetTextures(program.textures);
}

Result<void> BakeCloudMedium::PrepareOne(BakeMaterialEvaluator& evaluator,
                                         Span<const material::IrValueId> roots) noexcept {
    BakeMaterialEvaluatorOptions options;
    options.pixelTexCoordSource = BakeMaterialTexCoordSource::Supply;
    auto prepared = evaluator.Prepare(*program_.module, roots, *program_.table, options);
    if (!prepared) {
        failedValue_ = evaluator.FailedValue();
    }

    return prepared;
}

Result<void> BakeCloudMedium::Prepare() noexcept {
    prepared_ = false;
    failedValue_ = material::NoIrValue;
    const BakeCloudRoots& roots = program_.roots;
    const bool hasExtinction = roots.extinction != material::NoIrValue;
    const material::IrValueId extinction[] = {roots.extinction};
    if (auto prepared =
            PrepareOne(extinction_, Span<const material::IrValueId>(extinction, hasExtinction));
        !prepared) {
        return prepared;
    }

    material::IrValueId full[bake_cloud_medium::MaxFullRoots];
    uint32 count = 0;
    const auto add = [&full, &count](material::IrValueId root) noexcept {
        if (root != material::NoIrValue) {
            full[count++] = root;
        }
    };

    add(roots.extinction);
    add(roots.albedo);
    add(roots.emissive);
    add(roots.ambientOcclusion);
    for (uint32 output = 0; program_.advanced && output < BakeCloudConservativeDensity; ++output) {
        add(roots.outputs[output]);
    }

    if (auto prepared = PrepareOne(full_, Span<const material::IrValueId>(full, count));
        !prepared) {
        return prepared;
    }

    if (program_.hasConservativeDensity) {
        const material::IrValueId density[] = {roots.outputs[BakeCloudConservativeDensity]};
        if (auto prepared = PrepareOne(density_, density); !prepared) {
            return prepared;
        }
    }

    prepared_ = true;
    return Result<void>::Success();
}

Result<void> BakeCloudMedium::Evaluate(BakeMaterialEvaluator& evaluator, uint32 count) noexcept {
    BakeMaterialBatch batch;
    batch.kind = BakeMaterialBatchKind::Vertex;
    batch.laneCount = count;
    auto evaluated = evaluator.Evaluate(batch, supply_);
    if (!evaluated) {
        failedValue_ = evaluator.FailedValue();
    }

    return evaluated;
}

void BakeCloudMedium::Store(render::VolumetricCloudMediumUse use, uint32 lane,
                            render::VolumetricCloudMediumValue& value) const noexcept {
    using namespace bake_cloud_medium;
    // 결과가 없는 칸은 셰이더 DefaultSurfaceAttributes의 값이다.
    const BakeCloudRoots& roots = program_.roots;
    if (use == VolumetricCloudMediumUse::Extinction) {
        value.extinction = SlotColor(extinction_, roots.extinction, lane, Vec3d(1.0, 1.0, 1.0));
        return;
    }

    value.extinction = SlotColor(full_, roots.extinction, lane, Vec3d(1.0, 1.0, 1.0));
    value.albedo = SlotColor(full_, roots.albedo, lane, Vec3d::Zero());
    value.emissive = SlotColor(full_, roots.emissive, lane, Vec3d::Zero());
    value.ambientOcclusion = SlotScalar(full_, roots.ambientOcclusion, lane, 1.0);
    if (!program_.advanced) {
        return;
    }

    const auto output = [this, lane, &roots](uint32 index, double fallback) noexcept {
        return SlotScalar(full_, roots.outputs[index], lane, fallback);
    };

    value.phaseG = output(BakeCloudPhaseG, 0.0);
    value.phaseG2 = output(BakeCloudPhaseG2, 0.0);
    value.phaseBlend = output(BakeCloudPhaseBlend, 0.0);
    value.multiScatteringScattering = output(BakeCloudMultiScatteringScattering, 1.0);
    value.multiScatteringExtinction = output(BakeCloudMultiScatteringExtinction, 1.0);
    value.multiScatteringPhase = output(BakeCloudMultiScatteringPhase, 1.0);
}

Result<void> BakeCloudMedium::Sample(render::VolumetricCloudMediumUse use,
                                     Span<const render::VolumetricCloudMediumPoint> points,
                                     Span<render::VolumetricCloudMediumValue> values) noexcept {
    using namespace bake_cloud_medium;
    const usize count = points.Size();
    failedValue_ = material::NoIrValue;
    if (!prepared_ || count == 0 || count > MaxPoints || values.Size() != count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    BakeMaterialEvaluator& main = use == VolumetricCloudMediumUse::Extinction ? extinction_ : full_;
    if (!program_.hasConservativeDensity) {
        supply_.SetPoints(points, {});
        if (auto evaluated = Evaluate(main, static_cast<uint32>(count)); !evaluated) {
            return evaluated;
        }

        for (uint32 lane = 0; lane < count; ++lane) {
            Store(use, lane, values[lane]);
        }

        return Result<void>::Success();
    }

    supply_.SetPoints(points, {});
    if (auto evaluated = Evaluate(density_, static_cast<uint32>(count)); !evaluated) {
        return evaluated;
    }

    // 매질이 있을 수 있는 점만 앞으로 모은다(NaN은 셰이더의 > 비교처럼 없음이다). 광선 값은 밀도와
    // 관계없이 읽는다.
    const bool keepsAll = use == VolumetricCloudMediumUse::RayValues;
    VolumetricCloudMediumPoint kept[MaxPoints];
    Vec4 densities[MaxPoints];
    uint32 sources[MaxPoints];
    uint32 keptCount = 0;
    const BakeMaterialSlot slot =
        density_.Slot(program_.roots.outputs[BakeCloudConservativeDensity]);
    for (uint32 lane = 0; lane < count; ++lane) {
        const uint32* words = slot.Lane(lane);
        const Vec4 density(EvalFloat(words[0]), EvalFloat(words[1]), EvalFloat(words[2]),
                           EvalFloat(words[3]));
        values[lane].conservativeDensity = density.x;
        if (keepsAll || density.x > 0.0f) {
            kept[keptCount] = points[lane];
            densities[keptCount] = density;
            sources[keptCount++] = lane;
        }
    }

    if (keptCount == 0) {
        return Result<void>::Success();
    }

    supply_.SetPoints(Span<const VolumetricCloudMediumPoint>(kept, keptCount),
                      Span<const Vec4>(densities, keptCount));
    if (auto evaluated = Evaluate(main, keptCount); !evaluated) {
        return evaluated;
    }

    for (uint32 lane = 0; lane < keptCount; ++lane) {
        Store(use, lane, values[sources[lane]]);
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
