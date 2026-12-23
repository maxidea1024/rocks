#include "BakeSurfaceEvaluate.h"

#include "../Material/BakeMaterialEvaluator.h"
#include "../Material/BakeMaterialSupply.h"
#include "BakeGridTriangle.h"
#include "BakeSurfaceTexel.h"

#include <IgnisCore/Scene/BakeSurfaceChannelInfo.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <Platform/FloatingPointEnvironment.h>

// 표면 평가(Docs/Design/Ignis 14.9.5·14.9.9절).
namespace rocks::bake_surface {

namespace {

namespace bake_surface_evaluate {

using bake_material::BakeMaterialBatch;
using bake_material::BakeMaterialBatchKind;
using bake_material::BakeMaterialEvaluator;
using bake_material::BakeMaterialLanes;
using bake_material::BakeMaterialQuads;
using bake_material::BakeMaterialSupply;

constexpr uint32 QuadSide = bake_material::BakeMaterialQuadLanes;
constexpr uint32 QuadTexels = QuadSide * QuadSide;
constexpr uint32 MaxRoots = 6;
constexpr double TexelCenter = 0.5;

// 묶음 안 quad 번호와 quad 칸의 lane 번호다(칸 = y × 8 + x).
uint32 LaneOf(uint32 quad, uint32 texel) noexcept {
    constexpr uint32 Side = bake_material::BakeMaterialGridSide;
    constexpr uint32 Row = bake_material::BakeMaterialQuadSide;
    const uint32 x = (quad % Row) * QuadSide + texel % QuadSide;
    const uint32 y = (quad / Row) * QuadSide + texel / QuadSide;
    return y * Side + x;
}

bool IsGrid(const BakeSurfaceEvaluation& evaluation) noexcept {
    return evaluation.vertices.IsEmpty();
}

// 묶음 하나의 자리와 결과 원소 번호다.
struct Batch {
    bake_material::BakeSupplyQuad quads[BakeMaterialQuads];
    float barycentrics[BakeMaterialLanes * bake_material::BakeMaterialBarycentrics] = {};
    // 칸마다 결과를 쓸 원소(texel 또는 정점) 번호다(resultLanes가 켜진 칸만 뜻이 있다).
    uint32 elements[BakeMaterialLanes] = {};
    uint64 resultLanes = 0;
    uint32 laneCount = BakeMaterialLanes;
};

// quad 네 칸의 무게중심이다. 보수적 평가면 소유한 칸의 표본점이 삼각형 위에 오도록 네 칸을 함께
// 옮긴다(결정 IGD61).
void PlaceQuad(const BakeSurfaceEvaluation& evaluation, const BakeSurfaceQuad& quad, uint32 slot,
               Batch& out) noexcept {
    BakeGridTriangle shape;
    // 덮은 삼각형이므로 늘 놓을 수 있다.
    (void)MakeBakeGridTriangle(evaluation.geometry, quad.triangle, evaluation.view.gridSide, shape);
    const auto centerOf = [&quad](uint32 texel) noexcept {
        return Vec2d(quad.texelX + texel % QuadSide + TexelCenter,
                     quad.texelY + texel / QuadSide + TexelCenter);
    };

    Vec2d shift(0.0, 0.0);
    if (quad.conservative) {
        uint32 owned = 0;
        while (owned + 1 < QuadTexels && ((quad.lanes >> owned) & 1u) == 0) {
            ++owned;
        }

        const Vec2d center = centerOf(owned);
        const Vec2d closest = ClosestBakeGridPoint(shape, center);
        shift = Vec2d(closest.x - center.x, closest.y - center.y);
    }

    out.quads[slot] = bake_material::BakeSupplyQuad{quad.texelX, quad.texelY, quad.triangle};
    for (uint32 texel = 0; texel < QuadTexels; ++texel) {
        const Vec2d center = centerOf(texel);
        const Vec2 weights =
            BakeGridBarycentrics(shape, Vec2d(center.x + shift.x, center.y + shift.y));
        const uint32 lane = LaneOf(slot, texel);
        out.barycentrics[lane * bake_material::BakeMaterialBarycentrics] = weights.x;
        out.barycentrics[lane * bake_material::BakeMaterialBarycentrics + 1] = weights.y;
        out.elements[lane] = (quad.texelY + texel / QuadSide) * evaluation.view.gridSide +
                             quad.texelX + texel % QuadSide;
    }
}

void PlaceGrid(const BakeSurfaceEvaluation& evaluation, uint32 batch, Batch& out) noexcept {
    const usize first = static_cast<usize>(batch) * BakeMaterialQuads;
    for (uint32 slot = 0; slot < BakeMaterialQuads; ++slot) {
        // 마지막 묶음의 빈 자리는 마지막 평가를 되풀이하고 결과를 담지 않는다.
        const bool present = first + slot < evaluation.quads.Size();
        const usize index = present ? first + slot : evaluation.quads.Size() - 1;
        const BakeSurfaceQuad& quad = evaluation.quads[index];
        PlaceQuad(evaluation, quad, slot, out);
        for (uint32 texel = 0; present && texel < QuadTexels; ++texel) {
            if (((quad.lanes >> texel) & 1u) != 0) {
                out.resultLanes |= uint64{1} << LaneOf(slot, texel);
            }
        }
    }
}

void PlaceVertices(const BakeSurfaceEvaluation& evaluation, uint32 batch, Batch& out) noexcept {
    const usize first = static_cast<usize>(batch) * BakeMaterialLanes;
    const usize left = evaluation.vertices.Size() - first;
    out.laneCount = left < BakeMaterialLanes ? static_cast<uint32>(left) : BakeMaterialLanes;
    for (uint32 lane = 0; lane < out.laneCount; ++lane) {
        out.elements[lane] = evaluation.vertices[first + lane];
        out.resultLanes |= uint64{1} << lane;
    }
}

// 작업 하나다. RunWithDeterministicFloatingPoint가 Run을 부른다.
struct Task {
    Allocator& allocator;
    const BakeSurfaceEvaluation& evaluation;
    uint32 firstBatch;
    uint32 batchCount;
    ErrorCode error = ErrorCode::None;
    Optional<BakeSurfaceFailure> failure;

    void Fail(uint32 batch, material::IrValueId value) noexcept {
        failure = BakeSurfaceFailure{batch, value};
    }

    void Run() noexcept {
        const BakeSurfacePlan& plan = *evaluation.plan;
        const BakeSurfaceRoots& roots = plan.passes[evaluation.pass].roots;
        const material::IrValueId all[MaxRoots] = {roots.baseColor, roots.emissive,
                                                   roots.normal,    roots.shadingModel,
                                                   roots.opacity,   roots.opacityMask};
        material::IrValueId present[MaxRoots];
        uint32 presentCount = 0;
        for (const material::IrValueId root : all) {
            if (root != material::NoIrValue) {
                present[presentCount++] = root;
            }
        }

        BakeMaterialEvaluator evaluator(allocator);
        if (auto prepared = evaluator.Prepare(
                *evaluation.module, Span<const material::IrValueId>(present, presentCount),
                *evaluation.table, plan.options);
            !prepared) {
            if (prepared.Error() == ErrorCode::OutOfMemory) {
                error = prepared.Error();
            } else {
                Fail(firstBatch, evaluator.FailedValue());
            }

            return;
        }

        if (evaluation.mesh != nullptr) {
            BakeMaterialSupply supply(*evaluation.table, *evaluation.values, *evaluation.mesh,
                                      *evaluation.instance, evaluation.view);
            RunBatches(evaluator, supply);
        } else {
            BakeMaterialSupply supply(*evaluation.table, *evaluation.values, evaluation.view);
            RunBatches(evaluator, supply);
        }
    }

    void RunBatches(BakeMaterialEvaluator& evaluator, BakeMaterialSupply& supply) noexcept {
        supply.SetTextures(evaluation.textures);
        for (uint32 index = 0; index < batchCount && error == ErrorCode::None; ++index) {
            const uint32 batch = firstBatch + index;
            if (!RunBatch(evaluator, supply, batch)) {
                return;
            }
        }
    }

    // 실패하면 거짓이다(failure나 error를 적었다).
    bool RunBatch(BakeMaterialEvaluator& evaluator, BakeMaterialSupply& supply,
                  uint32 batchIndex) noexcept {
        Batch placed;
        BakeMaterialBatch batch;
        bake_material::BakeSupplyPlace place;
        if (IsGrid(evaluation)) {
            PlaceGrid(evaluation, batchIndex, placed);
            batch.barycentrics = placed.barycentrics;
            place.quads = placed.quads;
        } else {
            PlaceVertices(evaluation, batchIndex, placed);
            batch.kind = BakeMaterialBatchKind::Vertex;
            place.vertices = Span<const uint32>(placed.elements, placed.laneCount);
        }

        batch.laneCount = placed.laneCount;
        batch.resultLanes = placed.resultLanes;
        if (!supply.SetPlace(place)) {
            Fail(batchIndex, material::NoIrValue);
            return false;
        }

        if (auto evaluated = evaluator.Evaluate(batch, supply); !evaluated) {
            if (evaluated.Error() == ErrorCode::OutOfMemory) {
                error = evaluated.Error();
            } else {
                Fail(batchIndex, evaluator.FailedValue());
            }

            return false;
        }

        const BakeSurfaceTexel texel(*evaluation.plan, evaluation.plan->passes[evaluation.pass],
                                     evaluator);
        for (uint32 lane = 0; lane < placed.laneCount; ++lane) {
            if (((placed.resultLanes >> lane) & 1u) != 0) {
                texel.Store(lane, placed.elements[lane], *evaluation.channels);
            }
        }

        return true;
    }
};

} // namespace bake_surface_evaluate

} // namespace

Result<void> PrepareBakeSurfaceChannels(const BakeSurfaceChannelUse& use, uint32 size,
                                        usize elements, BakeSurfaceChannels& channels) noexcept {
    for (const BakeSurfaceChannelInfo& info : BakeSurfaceChannelTable) {
        if (!(use.*info.use)) {
            continue;
        }

        BakeSurfaceImage& image = channels.*info.image;
        image.size = size;
        image.components = info.components;
        // 비운 뒤 늘리므로 모든 값이 0이다.
        image.values.Clear();
        if (auto sized = image.values.TryResize(elements * info.components); !sized) {
            return sized;
        }
    }

    return Result<void>::Success();
}

Result<void> FillConstantBakeSurface(const BakeSurfacePlan& plan,
                                     BakeSurfaceChannels& channels) noexcept {
    const uint32 size = plan.passes[0].size;
    if (auto prepared = PrepareBakeSurfaceChannels(plan.channels, size,
                                                   static_cast<usize>(size) * size, channels);
        !prepared) {
        return prepared;
    }

    const uint16 one = StoredBakeChannelValue(1.0f);
    for (uint16& value : channels.transmission.values) {
        value = one;
    }

    return Result<void>::Success();
}

uint32 BakeSurfaceBatchCount(const BakeSurfaceEvaluation& evaluation) noexcept {
    const bool grid = bake_surface_evaluate::IsGrid(evaluation);
    const usize count = grid ? evaluation.quads.Size() : evaluation.vertices.Size();
    const usize perBatch =
        grid ? bake_material::BakeMaterialQuads : bake_material::BakeMaterialLanes;
    return static_cast<uint32>((count + perBatch - 1) / perBatch);
}

Result<Optional<BakeSurfaceFailure>>
EvaluateBakeSurfaceBatches(Allocator& allocator, const BakeSurfaceEvaluation& evaluation,
                           uint32 firstBatch, uint32 batchCount) noexcept {
    using FailureResult = Result<Optional<BakeSurfaceFailure>>;
    if (batchCount == 0) {
        return FailureResult::Success(Optional<BakeSurfaceFailure>{});
    }

    bake_surface_evaluate::Task task{allocator,  evaluation,      firstBatch,
                                     batchCount, ErrorCode::None, {}};
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept { static_cast<bake_surface_evaluate::Task*>(context)->Run(); },
        &task);
    return task.error == ErrorCode::None ? FailureResult::Success(Move(task.failure))
                                         : FailureResult::Failure(task.error);
}

} // namespace rocks::bake_surface
