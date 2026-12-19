#include "BakeMaterialOperations.h"

namespace rocks::bake_material_operations {

namespace {

using bake_material::BakeMaterialStatus;
using material::IrOp;

struct OperationRow {
    IrOp op;
    BakeMaterialStatus status;
};

constexpr BakeMaterialStatus Exact = BakeMaterialStatus::Exact;
constexpr BakeMaterialStatus Unsupported = BakeMaterialStatus::Unsupported;
constexpr BakeMaterialStatus Contract = BakeMaterialStatus::Contract;

// 번호 순 테이블이다(행의 op가 번호와 같음을 아래 검사가 확인한다).
constexpr OperationRow Operations[] = {
    {IrOp::Constant, Exact},
    {IrOp::Splat, Exact},
    {IrOp::Swizzle, Exact},
    {IrOp::Append, Exact},
    {IrOp::Convert, Exact},
    {IrOp::Select, Exact},
    {IrOp::Branch, Exact},
    {IrOp::BitwiseNot, Exact},
    {IrOp::Negate, Exact},
    {IrOp::Not, Exact},
    {IrOp::Abs, Exact},
    {IrOp::ACos, Exact},
    {IrOp::ACosFast, Exact},
    {IrOp::ACosh, Exact},
    {IrOp::ASin, Exact},
    {IrOp::ASinFast, Exact},
    {IrOp::ASinh, Exact},
    {IrOp::ATan, Exact},
    {IrOp::ATanFast, Exact},
    {IrOp::ATanh, Exact},
    {IrOp::Ceil, Exact},
    {IrOp::Cos, Exact},
    {IrOp::Cosh, Exact},
    {IrOp::Exponential, Exact},
    {IrOp::Exponential2, Exact},
    {IrOp::Floor, Exact},
    {IrOp::Frac, Exact},
    {IrOp::IsFinite, Exact},
    {IrOp::IsInf, Exact},
    {IrOp::IsNan, Exact},
    {IrOp::Length, Exact},
    {IrOp::Logarithm, Exact},
    {IrOp::Logarithm10, Exact},
    {IrOp::Logarithm2, Exact},
    {IrOp::WorldPositionTile, Exact},
    {IrOp::Reciprocal, Exact},
    {IrOp::Round, Exact},
    {IrOp::Rsqrt, Exact},
    {IrOp::Saturate, Exact},
    {IrOp::Sign, Exact},
    {IrOp::Sin, Exact},
    {IrOp::Sinh, Exact},
    {IrOp::Sqrt, Exact},
    {IrOp::Tan, Exact},
    {IrOp::Tanh, Exact},
    {IrOp::Transpose, Exact},
    {IrOp::Truncate, Exact},
    {IrOp::Normalize, Exact},
    {IrOp::Ddx, Exact},
    {IrOp::Ddy, Exact},
    {IrOp::Equals, Exact},
    {IrOp::GreaterThan, Exact},
    {IrOp::GreaterThanOrEquals, Exact},
    {IrOp::LessThan, Exact},
    {IrOp::LessThanOrEquals, Exact},
    {IrOp::NotEquals, Exact},
    {IrOp::And, Exact},
    {IrOp::Or, Exact},
    {IrOp::Add, Exact},
    {IrOp::Subtract, Exact},
    {IrOp::Multiply, Exact},
    {IrOp::MatrixMultiply, Exact},
    {IrOp::Divide, Exact},
    {IrOp::Modulo, Exact},
    {IrOp::BitwiseAnd, Exact},
    {IrOp::BitwiseOr, Exact},
    {IrOp::BitwiseXor, Exact},
    {IrOp::BitShiftLeft, Exact},
    {IrOp::BitShiftRight, Exact},
    {IrOp::ATan2, Exact},
    {IrOp::ATan2Fast, Exact},
    {IrOp::Cross, Exact},
    {IrOp::Distance, Exact},
    {IrOp::Dot, Exact},
    {IrOp::Fmod, Exact},
    {IrOp::Max, Exact},
    {IrOp::Min, Exact},
    {IrOp::Pow, Exact},
    {IrOp::Step, Exact},
    {IrOp::Clamp, Exact},
    {IrOp::Lerp, Exact},
    {IrOp::Smoothstep, Exact},
    // 문맥 값은 문맥 값 테이블(14.9.3절)이 상태를 정한다.
    {IrOp::Extern, Exact},
    {IrOp::Interpolate, Exact},
    {IrOp::Pending, Contract},
    {IrOp::Parameter, Exact},
    {IrOp::CollectionValue, Exact},
    {IrOp::Texture, Exact},
    {IrOp::TextureSample, Exact},
    {IrOp::AddressDemote, Exact},
    {IrOp::TextureSize, Exact},
    {IrOp::SurfaceRef, Contract},
    {IrOp::AttributesRef, Contract},
    {IrOp::Library, Exact},
    // Custom HLSL 원문은 CPU에서 해석하지 않는다(14.9.2절).
    {IrOp::CustomArguments, Unsupported},
    {IrOp::CustomCall, Unsupported},
    {IrOp::CustomOutput, Unsupported},
    {IrOp::AggregateRef, Contract},
    {IrOp::SubsurfaceProfile, Exact},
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

} // namespace rocks::bake_material
