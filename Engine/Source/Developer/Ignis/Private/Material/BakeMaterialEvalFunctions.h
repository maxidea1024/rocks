#pragma once

#include "BakeMaterialEvalContext.h"

// 연산 평가 함수다(Docs/Design/Ignis 14.9.2절 "연산 테이블"·"하위 단계" IG4a2a). 연산 테이블
// (BakeMaterialOperations.cpp)이 연산 번호마다 하나를 고른다. 모두 BakeMaterialEvalFunction
// 서명이고, 여러 연산을 받는 함수는 value.op로 가른다. 값의 뜻은 생성 원문(MaterialSourceWriter)이
// 내는 HLSL을 DXC가 내리는 식 그대로다(14.9.2절 "값의 뜻").
namespace rocks::bake_material {

// 구조(BakeMaterialEvalStructure.cpp): Constant·Splat·Swizzle·Append·Convert·Select·Branch.
Result<void> OpConstant(const BakeMaterialEvalContext& context, const material::IrValue& value,
                        BakeMaterialSlot out) noexcept;
Result<void> OpSplat(const BakeMaterialEvalContext& context, const material::IrValue& value,
                     BakeMaterialSlot out) noexcept;
Result<void> OpSwizzle(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept;
Result<void> OpAppend(const BakeMaterialEvalContext& context, const material::IrValue& value,
                      BakeMaterialSlot out) noexcept;
Result<void> OpConvert(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept;
// Select·Branch다(Branch는 평가기가 조건을 보고 고른 쪽만 계산해 둔다).
Result<void> OpSelect(const BakeMaterialEvalContext& context, const material::IrValue& value,
                      BakeMaterialSlot out) noexcept;

// 단항 산술(BakeMaterialEvalUnary.cpp): BitwiseNot·Negate·Not·Abs·Ceil·Floor·Frac·Round·Truncate·
// Saturate·Sign·IsFinite·IsInf·IsNan·Reciprocal·Rsqrt·Sqrt.
Result<void> OpUnary(const BakeMaterialEvalContext& context, const material::IrValue& value,
                     BakeMaterialSlot out) noexcept;
// Length·Normalize·Transpose(성분을 섞는 단항).
Result<void> OpLength(const BakeMaterialEvalContext& context, const material::IrValue& value,
                      BakeMaterialSlot out) noexcept;
Result<void> OpNormalize(const BakeMaterialEvalContext& context, const material::IrValue& value,
                         BakeMaterialSlot out) noexcept;
Result<void> OpTranspose(const BakeMaterialEvalContext& context, const material::IrValue& value,
                         BakeMaterialSlot out) noexcept;

// 초월 함수(BakeMaterialEvalTranscendental.cpp): 삼각·역삼각·쌍곡·지수·로그와 *Fast 근사.
Result<void> OpTranscendental(const BakeMaterialEvalContext& context,
                              const material::IrValue& value, BakeMaterialSlot out) noexcept;
// ATan2·ATan2Fast·Pow(이항 초월).
Result<void> OpTranscendental2(const BakeMaterialEvalContext& context,
                               const material::IrValue& value, BakeMaterialSlot out) noexcept;

// 이항·삼항(BakeMaterialEvalBinary.cpp).
// Equals·NotEquals·GreaterThan·GreaterThanOrEquals·LessThan·LessThanOrEquals.
Result<void> OpCompare(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept;
// And·Or(Bool).
Result<void> OpLogical(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept;
// Add·Subtract·Multiply·Divide·Modulo·Max·Min.
Result<void> OpArithmetic(const BakeMaterialEvalContext& context, const material::IrValue& value,
                          BakeMaterialSlot out) noexcept;
// BitwiseAnd·BitwiseOr·BitwiseXor·BitShiftLeft·BitShiftRight.
Result<void> OpBitwise(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept;
Result<void> OpCross(const BakeMaterialEvalContext& context, const material::IrValue& value,
                     BakeMaterialSlot out) noexcept;
Result<void> OpDistance(const BakeMaterialEvalContext& context, const material::IrValue& value,
                        BakeMaterialSlot out) noexcept;
Result<void> OpDot(const BakeMaterialEvalContext& context, const material::IrValue& value,
                   BakeMaterialSlot out) noexcept;
Result<void> OpFmod(const BakeMaterialEvalContext& context, const material::IrValue& value,
                    BakeMaterialSlot out) noexcept;
Result<void> OpStep(const BakeMaterialEvalContext& context, const material::IrValue& value,
                    BakeMaterialSlot out) noexcept;
Result<void> OpMatrixMultiply(const BakeMaterialEvalContext& context,
                              const material::IrValue& value, BakeMaterialSlot out) noexcept;
// Clamp·Lerp·Smoothstep.
Result<void> OpTernary(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept;

// Double(BakeMaterialEvalDouble.cpp — MaterialDouble.rsh 함수). 위 단항·이항·비교 함수가 Double
// 피연산자면 부른다.
Result<void> OpDoubleUnary(const BakeMaterialEvalContext& context, const material::IrValue& value,
                           BakeMaterialSlot out) noexcept;
Result<void> OpDoubleBinary(const BakeMaterialEvalContext& context, const material::IrValue& value,
                            BakeMaterialSlot out) noexcept;
Result<void> OpDoubleCompare(const BakeMaterialEvalContext& context, const material::IrValue& value,
                             BakeMaterialSlot out) noexcept;
// Double uv를 성분마다 주소 모드대로 Float로 낮춘다(UE LWCApplyAddressMode — 텍스처를 읽지 않는다).
Result<void> OpAddressDemote(const BakeMaterialEvalContext& context, const material::IrValue& value,
                             BakeMaterialSlot out) noexcept;

// 문맥 값(BakeMaterialEvalExtern.cpp): 형 계약을 확인하고 공급을 부른다.
Result<void> OpExtern(const BakeMaterialEvalContext& context, const material::IrValue& value,
                      BakeMaterialSlot out) noexcept;

// 계약 위반 연산(SurfaceRef·AttributesRef·AggregateRef·WorldPositionTile)이다. 늘
// InvalidArgument다.
Result<void> OpContract(const BakeMaterialEvalContext& context, const material::IrValue& value,
                        BakeMaterialSlot out) noexcept;

} // namespace rocks::bake_material
