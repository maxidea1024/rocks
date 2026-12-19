#include "BakeMaterialEvalFunctions.h"

#include "BakeMaterialEvalCommon.h"

#include <MaterialCompiler/MaterialContextValueType.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/MaterialContextValue.h>

// 공급 호출(문맥 값·파라미터·컬렉션·profile)과 계약 위반 연산이다(Docs/Design/Ignis 14.9.2절 "형
// 계약"·"계약 위반 넷"·IG4a2b "공급 호출").
namespace rocks::bake_material_extern {

namespace {

// 인자 칸 수의 상한이다(IrValue 피연산자 칸 수).
constexpr uint32 MaxArguments = material::MaxIrOperands;
// TexCoord 결과 성분 수(float2)다.
constexpr uint32 TexCoordComponents = 2;

// 픽셀 단계 TexCoord(k)다: 원문 MaterialPassTexCoords[k] — CustomizedUv k의 보간 값, 없거나 k ≥
// 8이면 (0, 0)(원문 0 채움·배열 밖 고정값).
void PixelTexCoord(const bake_material::BakeMaterialEvalContext& context,
                   const material::IrValue& value, bake_material::BakeMaterialSlot out) noexcept {
    const bake_material::BakeMaterialStageState& stage = *context.stage;
    const bake_material::BakeMaterialSlot& channel = context.Operand(value, 0);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32 k = channel.Lane(lane)[0];
        uint32* result = out.Lane(lane);
        const material::IrValueId root = k < bake_material::BakeMaterialTexCoordChannels
                                             ? stage.customizedUvs[k]
                                             : material::NoIrValue;
        if (root == material::NoIrValue) {
            result[0] = 0;
            result[1] = 0;
            continue;
        }

        bake_material::EvalInterpolateLane(context, root, lane, TexCoordComponents, result);
    }
}

// PixelNormal이다(평가기가 대표 노멀 단계에서 채운 칸).
void PixelNormal(const bake_material::BakeMaterialEvalContext& context,
                 bake_material::BakeMaterialSlot out) noexcept {
    const bake_material::BakeMaterialSlot& normal = context.stage->pixelNormal;
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* source = normal.Lane(lane);
        uint32* result = out.Lane(lane);
        for (uint32 word = 0; word < out.width; ++word) {
            result[word] = source[word];
        }
    }
}

} // namespace

} // namespace rocks::bake_material_extern

namespace rocks::bake_material {

Result<void> OpExtern(const BakeMaterialEvalContext& context, const material::IrValue& value,
                      BakeMaterialSlot out) noexcept {
    // 형 계약: Extern은 형을 호출자가 정하므로 문맥 값 테이블의 형과 같아야 한다(MaterialCompiler
    // MaterialContextValueIrType — lowering과 같은 규칙). 어기면 IGN033 detail 3이다.
    const Span<const material::MaterialContextValue> table = material::MaterialContextValues();
    const uint64 index = value.immediate[0];
    material::IrType expected;
    if (index >= table.Size() ||
        !material::MaterialContextValueIrType(table[static_cast<usize>(index)], expected) ||
        expected != value.type ||
        value.operandCount != table[static_cast<usize>(index)].argumentCount) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // 평가기가 채우는 문맥 값이다(14.9.2절 IG4a2b — 픽셀 단계만).
    const BakeMaterialStageState* stage = context.stage;
    if (stage != nullptr && !stage->vertexStage) {
        if (index == stage->pixelNormalContext) {
            if (stage->pixelNormal.words == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            bake_material_extern::PixelNormal(context, out);
            return Result<void>::Success();
        }

        if (index == stage->texCoordContext &&
            stage->texCoordSource == BakeMaterialTexCoordSource::Interpolated) {
            bake_material_extern::PixelTexCoord(context, value, out);
            return Result<void>::Success();
        }
    }

    BakeMaterialSlot arguments[bake_material_extern::MaxArguments];
    for (uint32 at = 0; at < value.operandCount; ++at) {
        arguments[at] = context.Operand(value, at);
    }

    return context.inputs->Extern(
        value, Span<const BakeMaterialSlot>(arguments, value.operandCount), *context.batch, out);
}

Result<void> OpParameter(const BakeMaterialEvalContext& context, const material::IrValue& value,
                         BakeMaterialSlot out) noexcept {
    return context.inputs->Parameter(value, out);
}

Result<void> OpCollectionValue(const BakeMaterialEvalContext& context,
                               const material::IrValue& value, BakeMaterialSlot out) noexcept {
    return context.inputs->Collection(value, out);
}

Result<void> OpSubsurfaceProfile(const BakeMaterialEvalContext& context,
                                 const material::IrValue& value, BakeMaterialSlot out) noexcept {
    // 런타임 상수 프로그램과 같은 식이다(MaterialRuntime.cpp — float(row) / 255). 행은 GBuffer 8
    // bit 칸이라 255 넘는 행은 공급 계약 위반이다(조용히 1을 넘기지 않는다).
    constexpr uint32 MaxProfileRow = 255;
    uint32 row = 0;
    if (auto supplied = context.inputs->SubsurfaceProfile(value, row); !supplied) {
        return supplied;
    }

    if (row > MaxProfileRow) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.Lane(0)[0] = EvalBits(static_cast<float>(row) / material::SubsurfaceProfileRowDivisor);
    return Result<void>::Success();
}

Result<void> OpContract(const BakeMaterialEvalContext&, const material::IrValue&,
                        BakeMaterialSlot) noexcept {
    // SurfaceRef·AttributesRef·AggregateRef(IR 정의 — 출력 노드·쓰는 곳이 접는다)와
    // WorldPositionTile(lowering이 만들지 않는 UE IR 전용 연산)은 모듈에 남지 않는다.
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::bake_material
