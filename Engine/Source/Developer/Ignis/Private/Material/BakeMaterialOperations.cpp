#include "BakeMaterialOperations.h"

#include "BakeMaterialEvalFunctions.h"

namespace rocks::bake_material_operations {

namespace {

using bake_material::BakeMaterialEvalFunction;
using bake_material::BakeMaterialStatus;
using material::IrOp;

struct OperationRow {
    IrOp op;
    BakeMaterialStatus status;
    // 평가 함수다. null은 상수 프로그램 전용 다섯(Parameter·profile 셋·TextureSize — 상수 블록이
    // 값을 준다, 결정 IGD56)과 미지원 연산(Custom 셋·SparseVolume 넷)이다.
    BakeMaterialEvalFunction evaluate;
};

constexpr BakeMaterialStatus Exact = BakeMaterialStatus::Exact;
constexpr BakeMaterialStatus Unsupported = BakeMaterialStatus::Unsupported;
constexpr BakeMaterialStatus Contract = BakeMaterialStatus::Contract;

// 번호 순 테이블이다(행의 op가 번호와 같음을 아래 검사가 확인한다).
constexpr OperationRow Operations[] = {
    {IrOp::Constant, Exact, bake_material::OpConstant},
    {IrOp::Splat, Exact, bake_material::OpSplat},
    {IrOp::Swizzle, Exact, bake_material::OpSwizzle},
    {IrOp::Append, Exact, bake_material::OpAppend},
    {IrOp::Convert, Exact, bake_material::OpConvert},
    {IrOp::Select, Exact, bake_material::OpSelect},
    {IrOp::Branch, Exact, bake_material::OpSelect},
    {IrOp::BitwiseNot, Exact, bake_material::OpUnary},
    {IrOp::Negate, Exact, bake_material::OpUnary},
    {IrOp::Not, Exact, bake_material::OpUnary},
    {IrOp::Abs, Exact, bake_material::OpUnary},
    {IrOp::ACos, Exact, bake_material::OpTranscendental},
    {IrOp::ACosFast, Exact, bake_material::OpTranscendental},
    {IrOp::ACosh, Exact, bake_material::OpTranscendental},
    {IrOp::ASin, Exact, bake_material::OpTranscendental},
    {IrOp::ASinFast, Exact, bake_material::OpTranscendental},
    {IrOp::ASinh, Exact, bake_material::OpTranscendental},
    {IrOp::ATan, Exact, bake_material::OpTranscendental},
    {IrOp::ATanFast, Exact, bake_material::OpTranscendental},
    {IrOp::ATanh, Exact, bake_material::OpTranscendental},
    {IrOp::Ceil, Exact, bake_material::OpUnary},
    {IrOp::Cos, Exact, bake_material::OpTranscendental},
    {IrOp::Cosh, Exact, bake_material::OpTranscendental},
    {IrOp::Exponential, Exact, bake_material::OpTranscendental},
    {IrOp::Exponential2, Exact, bake_material::OpTranscendental},
    {IrOp::Floor, Exact, bake_material::OpUnary},
    {IrOp::Frac, Exact, bake_material::OpUnary},
    {IrOp::IsFinite, Exact, bake_material::OpUnary},
    {IrOp::IsInf, Exact, bake_material::OpUnary},
    {IrOp::IsNan, Exact, bake_material::OpUnary},
    {IrOp::Length, Exact, bake_material::OpLength},
    {IrOp::Logarithm, Exact, bake_material::OpTranscendental},
    {IrOp::Logarithm10, Exact, bake_material::OpTranscendental},
    {IrOp::Logarithm2, Exact, bake_material::OpTranscendental},
    {IrOp::WorldPositionTile, Contract, bake_material::OpContract},
    {IrOp::Reciprocal, Exact, bake_material::OpUnary},
    {IrOp::Round, Exact, bake_material::OpUnary},
    {IrOp::Rsqrt, Exact, bake_material::OpUnary},
    {IrOp::Saturate, Exact, bake_material::OpUnary},
    {IrOp::Sign, Exact, bake_material::OpUnary},
    {IrOp::Sin, Exact, bake_material::OpTranscendental},
    {IrOp::Sinh, Exact, bake_material::OpTranscendental},
    {IrOp::Sqrt, Exact, bake_material::OpUnary},
    {IrOp::Tan, Exact, bake_material::OpTranscendental},
    {IrOp::Tanh, Exact, bake_material::OpTranscendental},
    {IrOp::Transpose, Exact, bake_material::OpTranspose},
    {IrOp::Truncate, Exact, bake_material::OpUnary},
    {IrOp::Normalize, Exact, bake_material::OpNormalize},
    {IrOp::Ddx, Exact, bake_material::OpDerivative},
    {IrOp::Ddy, Exact, bake_material::OpDerivative},
    {IrOp::Equals, Exact, bake_material::OpCompare},
    {IrOp::GreaterThan, Exact, bake_material::OpCompare},
    {IrOp::GreaterThanOrEquals, Exact, bake_material::OpCompare},
    {IrOp::LessThan, Exact, bake_material::OpCompare},
    {IrOp::LessThanOrEquals, Exact, bake_material::OpCompare},
    {IrOp::NotEquals, Exact, bake_material::OpCompare},
    {IrOp::And, Exact, bake_material::OpLogical},
    {IrOp::Or, Exact, bake_material::OpLogical},
    {IrOp::Add, Exact, bake_material::OpArithmetic},
    {IrOp::Subtract, Exact, bake_material::OpArithmetic},
    {IrOp::Multiply, Exact, bake_material::OpArithmetic},
    {IrOp::MatrixMultiply, Exact, bake_material::OpMatrixMultiply},
    {IrOp::Divide, Exact, bake_material::OpArithmetic},
    {IrOp::Modulo, Exact, bake_material::OpArithmetic},
    {IrOp::BitwiseAnd, Exact, bake_material::OpBitwise},
    {IrOp::BitwiseOr, Exact, bake_material::OpBitwise},
    {IrOp::BitwiseXor, Exact, bake_material::OpBitwise},
    {IrOp::BitShiftLeft, Exact, bake_material::OpBitwise},
    {IrOp::BitShiftRight, Exact, bake_material::OpBitwise},
    {IrOp::ATan2, Exact, bake_material::OpTranscendental2},
    {IrOp::ATan2Fast, Exact, bake_material::OpTranscendental2},
    {IrOp::Cross, Exact, bake_material::OpCross},
    {IrOp::Distance, Exact, bake_material::OpDistance},
    {IrOp::Dot, Exact, bake_material::OpDot},
    {IrOp::Fmod, Exact, bake_material::OpFmod},
    {IrOp::Max, Exact, bake_material::OpArithmetic},
    {IrOp::Min, Exact, bake_material::OpArithmetic},
    {IrOp::Pow, Exact, bake_material::OpTranscendental2},
    {IrOp::Step, Exact, bake_material::OpStep},
    {IrOp::Clamp, Exact, bake_material::OpTernary},
    {IrOp::Lerp, Exact, bake_material::OpTernary},
    {IrOp::Smoothstep, Exact, bake_material::OpTernary},
    // 문맥 값은 문맥 값 테이블(14.9.3절)이 상태를 정한다.
    {IrOp::Extern, Exact, bake_material::OpExtern},
    {IrOp::Interpolate, Exact, bake_material::OpInterpolate},
    {IrOp::Pending, Exact, bake_material::OpPending},
    {IrOp::Parameter, Exact, nullptr},
    {IrOp::CollectionValue, Exact, bake_material::OpCollectionValue},
    {IrOp::Texture, Exact, bake_material::OpTexture},
    {IrOp::TextureSample, Exact, bake_material::OpTextureSample},
    {IrOp::AddressDemote, Exact, bake_material::OpAddressDemote},
    {IrOp::TextureSize, Exact, nullptr},
    {IrOp::SurfaceRef, Contract, bake_material::OpContract},
    {IrOp::AttributesRef, Contract, bake_material::OpContract},
    {IrOp::Library, Exact, bake_material::OpLibrary},
    // Custom HLSL 원문은 CPU에서 해석하지 않는다(14.9.2절).
    {IrOp::CustomArguments, Unsupported, nullptr},
    {IrOp::CustomCall, Unsupported, nullptr},
    {IrOp::CustomOutput, Unsupported, nullptr},
    {IrOp::AggregateRef, Contract, bake_material::OpContract},
    {IrOp::SubsurfaceProfile, Exact, nullptr},
    // sparse volume texture의 page table·tile은 굽기 텍스처로 풀지 않는다(결정 IGD77).
    {IrOp::SparseVolumeMipLevel, Unsupported, nullptr},
    {IrOp::SparseVolumePageTable, Unsupported, nullptr},
    {IrOp::SparseVolumeTileData, Unsupported, nullptr},
    {IrOp::SparseVolumeCombine, Unsupported, nullptr},
    {IrOp::ToonProfile, Exact, nullptr},
    {IrOp::SpecularProfile, Exact, nullptr},
    // 굽기 번역은 런타임 가상 텍스처를 읽지 않는다(BakeTarget — VirtualTexture 7.7절).
    {IrOp::VirtualTextureUv, Contract, bake_material::OpContract},
    {IrOp::VirtualTextureLoad, Contract, bake_material::OpContract},
    {IrOp::VirtualTextureSample, Contract, bake_material::OpContract},
    {IrOp::VirtualTextureUnpack, Contract, bake_material::OpContract},
    {IrOp::ResidentTextureMip, Exact, bake_material::OpResidentTextureMip},
};

static_assert(sizeof(Operations) / sizeof(Operations[0]) == material::IrOpCount,
              "every IR operation needs a bake status");

constexpr bool RowsInOrder() noexcept {
    for (uint32 index = 0; index < material::IrOpCount; ++index) {
        if (static_cast<uint32>(Operations[index].op) != index) {
            return false;
        }
    }

    return true;
}

static_assert(RowsInOrder(), "bake operation rows follow the IR operation numbers");

} // namespace

} // namespace rocks::bake_material_operations

namespace rocks::bake_material {

BakeMaterialStatus OperationStatus(material::IrOp op) noexcept {
    const uint32 index = static_cast<uint32>(op);
    return index < material::IrOpCount ? bake_material_operations::Operations[index].status
                                       : BakeMaterialStatus::Contract;
}

BakeMaterialEvalFunction OperationEvalFunction(material::IrOp op) noexcept {
    const uint32 index = static_cast<uint32>(op);
    return index < material::IrOpCount ? bake_material_operations::Operations[index].evaluate
                                       : nullptr;
}

} // namespace rocks::bake_material
