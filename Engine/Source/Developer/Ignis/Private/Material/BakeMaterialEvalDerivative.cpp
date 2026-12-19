#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialEvalFunctions.h"

// quad 미분이다(Docs/Design/Ignis 14.9.2절 "미분", IG4a2b — 결정 IGD43). 격자 묶음의 칸 (x, y)에서
// Ddx = v(x | 1, y) − v(x & ~1, y), Ddy = v(x, y | 1) − v(x, y & ~1)이다(HLSL ddx_fine·ddy_fine).
// 좁은 피연산자도 같은 식이다(v − v — inf·NaN이면 NaN). 정점 묶음은 0이다(정점에는 quad가 없다 —
// 근사 IGN021은 상태 검사가 낸다). 정점 단계의 미분은 계약 위반이다(번역기가 정점 단계에서
// 거부한다).
namespace rocks::bake_material {

Result<void> OpDerivative(const BakeMaterialEvalContext& context, const material::IrValue& value,
                          BakeMaterialSlot out) noexcept {
    if (context.stage != nullptr && context.stage->vertexStage) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BakeMaterialBatch& batch = *context.batch;
    const BakeMaterialSlot& source = context.Operand(value, 0);
    const uint32 components = EvalElements(value.type);
    const uint32 lanes = context.Lanes(out);
    const bool quads = batch.kind == BakeMaterialBatchKind::Grid;
    const bool horizontal = value.op == material::IrOp::Ddx;
    for (uint32 lane = 0; lane < lanes; ++lane) {
        uint32* result = out.Lane(lane);
        if (!quads) {
            for (uint32 component = 0; component < components; ++component) {
                result[component] = EvalBits(0.0f);
            }

            continue;
        }

        // quad 안의 두 칸이다(행 우선 8 × 8 — x는 bit 0, y는 bit 3).
        const uint32 x = lane % BakeMaterialGridSide;
        const uint32 y = lane / BakeMaterialGridSide;
        const uint32 firstX = horizontal ? (x & ~1u) : x;
        const uint32 secondX = horizontal ? (x | 1u) : x;
        const uint32 firstY = horizontal ? y : (y & ~1u);
        const uint32 secondY = horizontal ? y : (y | 1u);
        const uint32* first = source.Lane(firstY * BakeMaterialGridSide + firstX);
        const uint32* second = source.Lane(secondY * BakeMaterialGridSide + secondX);
        for (uint32 component = 0; component < components; ++component) {
            result[component] =
                EvalBits(EvalFloat(second[component]) - EvalFloat(first[component]));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
