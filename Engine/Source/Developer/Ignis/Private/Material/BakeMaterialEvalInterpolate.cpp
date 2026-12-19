#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialEvalFunctions.h"

// 정점 → 픽셀 보간이다(Docs/Design/Ignis 14.9.2절 IG4a2b "평가 순서" 2). 정점 루트의 꼭짓점 칸은
// 평가기가 정점 단계에서 채운다. 격자 묶음은 v0 + b1 · (v1 − v0) + b2 · (v2 − v0)(float, 이 순서,
// 축약 없음)이고 정점 묶음은 그 정점의 값이다.
namespace rocks::bake_material {

void EvalInterpolateLane(const BakeMaterialEvalContext& context, material::IrValueId root,
                         uint32 lane, uint32 elements, uint32* out) noexcept {
    const BakeMaterialStageState& stage = *context.stage;
    if (stage.cornerCount == 1) {
        const uint32* value = stage.corners[0][root].Lane(lane);
        for (uint32 element = 0; element < elements; ++element) {
            out[element] = value[element];
        }

        return;
    }

    constexpr uint32 BarycentricWidth = 2;
    const float b1 = context.batch->barycentrics[lane * BarycentricWidth];
    const float b2 = context.batch->barycentrics[lane * BarycentricWidth + 1];
    const uint32* v0 = stage.corners[0][root].Lane(lane);
    const uint32* v1 = stage.corners[1][root].Lane(lane);
    const uint32* v2 = stage.corners[2][root].Lane(lane);
    for (uint32 element = 0; element < elements; ++element) {
        const float first = EvalFloat(v0[element]);
        const float second = EvalFloat(v1[element]);
        const float third = EvalFloat(v2[element]);
        const float partial = first + b1 * (second - first);
        out[element] = EvalBits(partial + b2 * (third - first));
    }
}

Result<void> OpInterpolate(const BakeMaterialEvalContext& context, const material::IrValue& value,
                           BakeMaterialSlot out) noexcept {
    // 피연산자는 정점 단계 값이라 픽셀 단계에서는 계산하지 않는다(평가기가 쌓지 않는다). 꼭짓점
    // 칸이 없으면 계약 위반이다(정점 단계 안의 Interpolate — 번역기 StageViolation).
    const BakeMaterialStageState* stage = context.stage;
    if (stage == nullptr || stage->vertexStage || stage->cornerCount == 0 ||
        value.operandCount != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 피연산자가 정점 루트가 아니면(꼭짓점 칸 없음) 계약 위반이다(Prepare가 막지만 읽기 전에 한 번
    // 더 본다).
    const material::IrValueId root = value.operands[0];
    for (uint32 corner = 0; corner < stage->cornerCount; ++corner) {
        if (root >= stage->corners[corner].Size() ||
            stage->corners[corner][root].words == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const uint32 elements = EvalElements(value.type);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        EvalInterpolateLane(context, root, lane, elements, out.Lane(lane));
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
