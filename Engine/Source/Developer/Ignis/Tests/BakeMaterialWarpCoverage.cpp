#include "BakeMaterialWarpCases.h"

// 덮어야 할 (연산, 스칼라 종류) 쌍 테이블과 기록만 하는 분류 차이
// 목록이다(Docs/Design/Ignis 14.9.2절 IG4a2c "덮기", 14.9.7절 "허용 오차").
namespace rocks::bake_material_warp {

namespace warp_coverage_file {

using material::IrOp;
using material::IrScalar;

// Float 판: 원문을 낼 수 있는 89개 연산 가운데 Bool 전용(Not·And·Or)·정수 전용(bit·shift)과 Double
// 전용(AddressDemote)을 뺀 전부다.
// Int·UInt 판: 산술·비교·bit·shift·Convert·Select·Min·Max·Clamp(Negate·Abs·Sign은 Int만).
// Double 판: DoubleFunction이 내는 연산과 Convert·AddressDemote·Parameter다.
// Bool 판: Not·And·Or·같음 비교 둘·Select·Convert다.
#define IGNIS_WARP_INTEGER_PAIRS(scalar)                                                           \
    {IrOp::Convert, scalar}, {IrOp::Select, scalar}, {IrOp::BitwiseNot, scalar},                   \
        {IrOp::Equals, scalar}, {IrOp::GreaterThan, scalar}, {IrOp::GreaterThanOrEquals, scalar},  \
        {IrOp::LessThan, scalar}, {IrOp::LessThanOrEquals, scalar}, {IrOp::NotEquals, scalar},     \
        {IrOp::Add, scalar}, {IrOp::Subtract, scalar}, {IrOp::Multiply, scalar},                   \
        {IrOp::Divide, scalar}, {IrOp::Modulo, scalar}, {IrOp::BitwiseAnd, scalar},                \
        {IrOp::BitwiseOr, scalar}, {IrOp::BitwiseXor, scalar}, {IrOp::BitShiftLeft, scalar},       \
        {IrOp::BitShiftRight, scalar}, {IrOp::Max, scalar}, {IrOp::Min, scalar}, {                 \
        IrOp::Clamp, scalar                                                                        \
    }

constexpr WarpCoverage RequiredCoverage[] = {
    // Float다.
    {IrOp::Constant, IrScalar::Float},
    {IrOp::Splat, IrScalar::Float},
    {IrOp::Swizzle, IrScalar::Float},
    {IrOp::Append, IrScalar::Float},
    {IrOp::Convert, IrScalar::Float},
    {IrOp::Select, IrScalar::Float},
    {IrOp::Branch, IrScalar::Float},
    {IrOp::Negate, IrScalar::Float},
    {IrOp::Abs, IrScalar::Float},
    {IrOp::ACos, IrScalar::Float},
    {IrOp::ACosFast, IrScalar::Float},
    {IrOp::ACosh, IrScalar::Float},
    {IrOp::ASin, IrScalar::Float},
    {IrOp::ASinFast, IrScalar::Float},
    {IrOp::ASinh, IrScalar::Float},
    {IrOp::ATan, IrScalar::Float},
    {IrOp::ATanFast, IrScalar::Float},
    {IrOp::ATanh, IrScalar::Float},
    {IrOp::Ceil, IrScalar::Float},
    {IrOp::Cos, IrScalar::Float},
    {IrOp::Cosh, IrScalar::Float},
    {IrOp::Exponential, IrScalar::Float},
    {IrOp::Exponential2, IrScalar::Float},
    {IrOp::Floor, IrScalar::Float},
    {IrOp::Frac, IrScalar::Float},
    {IrOp::IsFinite, IrScalar::Float},
    {IrOp::IsInf, IrScalar::Float},
    {IrOp::IsNan, IrScalar::Float},
    {IrOp::Length, IrScalar::Float},
    {IrOp::Logarithm, IrScalar::Float},
    {IrOp::Logarithm10, IrScalar::Float},
    {IrOp::Logarithm2, IrScalar::Float},
    {IrOp::Reciprocal, IrScalar::Float},
    {IrOp::Round, IrScalar::Float},
    {IrOp::Rsqrt, IrScalar::Float},
    {IrOp::Saturate, IrScalar::Float},
    {IrOp::Sign, IrScalar::Float},
    {IrOp::Sin, IrScalar::Float},
    {IrOp::Sinh, IrScalar::Float},
    {IrOp::Sqrt, IrScalar::Float},
    {IrOp::Tan, IrScalar::Float},
    {IrOp::Tanh, IrScalar::Float},
    {IrOp::Transpose, IrScalar::Float},
    {IrOp::Truncate, IrScalar::Float},
    {IrOp::Normalize, IrScalar::Float},
    {IrOp::Ddx, IrScalar::Float},
    {IrOp::Ddy, IrScalar::Float},
    {IrOp::Equals, IrScalar::Float},
    {IrOp::GreaterThan, IrScalar::Float},
    {IrOp::GreaterThanOrEquals, IrScalar::Float},
    {IrOp::LessThan, IrScalar::Float},
    {IrOp::LessThanOrEquals, IrScalar::Float},
    {IrOp::NotEquals, IrScalar::Float},
    {IrOp::Add, IrScalar::Float},
    {IrOp::Subtract, IrScalar::Float},
    {IrOp::Multiply, IrScalar::Float},
    {IrOp::MatrixMultiply, IrScalar::Float},
    {IrOp::Divide, IrScalar::Float},
    {IrOp::Modulo, IrScalar::Float},
    {IrOp::ATan2, IrScalar::Float},
    {IrOp::ATan2Fast, IrScalar::Float},
    {IrOp::Cross, IrScalar::Float},
    {IrOp::Distance, IrScalar::Float},
    {IrOp::Dot, IrScalar::Float},
    {IrOp::Fmod, IrScalar::Float},
    {IrOp::Max, IrScalar::Float},
    {IrOp::Min, IrScalar::Float},
    {IrOp::Pow, IrScalar::Float},
    {IrOp::Step, IrScalar::Float},
    {IrOp::Clamp, IrScalar::Float},
    {IrOp::Lerp, IrScalar::Float},
    {IrOp::Smoothstep, IrScalar::Float},
    {IrOp::Extern, IrScalar::Float},
    {IrOp::Interpolate, IrScalar::Float},
    {IrOp::Pending, IrScalar::Float},
    {IrOp::Library, IrScalar::Float},
    {IrOp::Parameter, IrScalar::Float},
    {IrOp::CollectionValue, IrScalar::Float},
    {IrOp::SubsurfaceProfile, IrScalar::Float},
    {IrOp::ToonProfile, IrScalar::Float},
    {IrOp::SpecularProfile, IrScalar::Float},
    {IrOp::Texture, IrScalar::Float},
    {IrOp::TextureSample, IrScalar::Float},
    {IrOp::TextureSize, IrScalar::Float},
    {IrOp::ResidentTextureMip, IrScalar::Float},
    // Int·UInt다.
    IGNIS_WARP_INTEGER_PAIRS(IrScalar::Int),
    {IrOp::Negate, IrScalar::Int},
    {IrOp::Abs, IrScalar::Int},
    {IrOp::Sign, IrScalar::Int},
    IGNIS_WARP_INTEGER_PAIRS(IrScalar::UInt),
    // Double이다.
    {IrOp::Convert, IrScalar::Double},
    {IrOp::Select, IrScalar::Double},
    {IrOp::Negate, IrScalar::Double},
    {IrOp::Abs, IrScalar::Double},
    {IrOp::Ceil, IrScalar::Double},
    {IrOp::Floor, IrScalar::Double},
    {IrOp::Round, IrScalar::Double},
    {IrOp::Truncate, IrScalar::Double},
    {IrOp::Equals, IrScalar::Double},
    {IrOp::GreaterThan, IrScalar::Double},
    {IrOp::GreaterThanOrEquals, IrScalar::Double},
    {IrOp::LessThan, IrScalar::Double},
    {IrOp::LessThanOrEquals, IrScalar::Double},
    {IrOp::NotEquals, IrScalar::Double},
    {IrOp::Add, IrScalar::Double},
    {IrOp::Subtract, IrScalar::Double},
    {IrOp::Multiply, IrScalar::Double},
    {IrOp::Divide, IrScalar::Double},
    {IrOp::Max, IrScalar::Double},
    {IrOp::Min, IrScalar::Double},
    {IrOp::AddressDemote, IrScalar::Double},
    {IrOp::Parameter, IrScalar::Double},
    // Bool이다.
    {IrOp::Convert, IrScalar::Bool},
    {IrOp::Select, IrScalar::Bool},
    {IrOp::Not, IrScalar::Bool},
    {IrOp::Equals, IrScalar::Bool},
    {IrOp::NotEquals, IrScalar::Bool},
    {IrOp::And, IrScalar::Bool},
    {IrOp::Or, IrScalar::Bool},
};

#undef IGNIS_WARP_INTEGER_PAIRS

} // namespace warp_coverage_file

Span<const WarpCoverage> WarpRequiredCoverage() noexcept {
    return warp_coverage_file::RequiredCoverage;
}

// 아직 기록된 차이가 없다. 묶음 끝 WARP 실행에서 계약이 아닌 분류 차이가 나오면 여기에 배열로
// 적는다 (경우 이름, 특수값 줄 픽셀).
Span<const WarpClassDifference> WarpKnownClassDifferences() noexcept {
    return {};
}

} // namespace rocks::bake_material_warp
