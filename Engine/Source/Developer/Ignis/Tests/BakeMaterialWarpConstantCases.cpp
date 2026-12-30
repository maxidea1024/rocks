#include "BakeMaterialWarpCaseBuilder.h"
#include "BakeMaterialWarpCases.h"

#include <MaterialCompiler/MaterialIrOp.h>
#include <MaterialCompiler/MaterialIrParameter.h>

// 상수 블록·컬렉션 묶음 경우 표다(Docs/Design/Ignis 14.9.3절 "WARP 경우 셋"): Scalar·Vector·
// DoubleVector 파라미터와 파라미터 식, 컬렉션 scalar·vector·둘, profile 행 0과 0 아닌 행. CPU와
// GPU가 같은 float 배열을 읽으므로 확인하는 것은 칸 배치(어느 float4의 어느 성분)와 이름 묶기다.
// 픽셀 피연산자와 한 번 더하거나 곱한 값은 두 쪽 다 정확히 반올림하므로 오차는 0이다.
namespace rocks::bake_material_warp {

namespace warp_constant_cases_file {

using material::IrOp;
using material::IrParameterKind;
using material::IrScalar;

constexpr uint64 ParameterHigh = 0x16A3Cu;
// 컬렉션 둘이다(번호가 모듈 순서와 같다 — MaterialCollection0·1).
constexpr Guid FirstCollection{0x16A3Cu, 1u};
constexpr Guid SecondCollection{0x16A3Cu, 2u};
constexpr uint32 FirstCollectionVectors = 3;
constexpr uint32 SecondCollectionVectors = 4;
constexpr Guid Profile{0x16A3Cu, 0x50u};
// 0 아닌 profile 행이다(행 0만으로는 / 255 식을 확인하지 못한다).
constexpr uint32 ProfileRow = 37;
constexpr uint8 VectorComponents = 4;
constexpr double ScalarValue = 0.3;
constexpr double VectorValues[VectorComponents] = {0.1, -1.5, 3.25, 0.7};
// Double 파라미터 값이다(tile 0 밖 — tile·offset 두 칸이 모두 0이 아니다).
constexpr double PositionValues[VectorComponents] = {3145727.8125, -3145727.8125, 5.5, -9.25};
constexpr uint8 FirstTwo[] = {0, 1};
constexpr uint8 LastTwo[] = {2, 3};
constexpr uint8 Reversed[] = {2, 1, 0};

material::IrValueId Scalar(WarpCaseBuilder& b, uint64 id, double value) noexcept {
    material::IrParameter parameter;
    parameter.id = Guid{ParameterHigh, id};
    parameter.defaults[0] = value;
    return b.Take(b.Ir().Parameter(parameter));
}

material::IrValueId Vector(WarpCaseBuilder& b, uint64 id, IrParameterKind kind,
                           const double (&values)[VectorComponents]) noexcept {
    material::IrParameter parameter;
    parameter.id = Guid{ParameterHigh, id};
    parameter.kind = kind;
    parameter.type = kind == IrParameterKind::Vector ? material::IrFloat(VectorComponents)
                                                     : material::IrDouble(VectorComponents);
    for (uint32 component = 0; component < VectorComponents; ++component) {
        parameter.defaults[component] = values[component];
    }

    return b.Take(b.Ir().Parameter(parameter));
}

material::IrValueId BuildScalar(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.Pack(
        b.Take(b.Ir().Binary(IrOp::Multiply, Scalar(b, 1, ScalarValue), b.Operand(0, 1))));
}

material::IrValueId BuildVector(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.Pack(
        b.Take(b.Ir().Binary(IrOp::Add, Vector(b, 2, IrParameterKind::Vector, VectorValues),
                             b.Operand(0, VectorComponents))));
}

// Float3 멤버와 Float1 멤버가 한 float4에 묶인다(뒤 멤버의 첫 성분은 3).
material::IrValueId BuildPacked(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    const material::IrValueId reversed =
        b.Take(b.Ir().Swizzle(Vector(b, 2, IrParameterKind::Vector, VectorValues), Reversed));
    const material::IrValueId first =
        b.Take(b.Ir().Binary(IrOp::Multiply, reversed, b.Operand(0, 3)));
    const material::IrValueId second =
        b.Take(b.Ir().Binary(IrOp::Multiply, Scalar(b, 1, ScalarValue), b.Operand(1, 1)));
    return b.Pack(b.Take(b.Ir().Append(first, second)));
}

// 0 제수 식이다(상수 프로그램의 안전 제수 — 셰이더가 나누면 무한대).
material::IrValueId BuildExpression(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    const material::IrValueId quotient =
        b.Take(b.Ir().Binary(IrOp::Divide, Scalar(b, 1, ScalarValue), Scalar(b, 3, 0.0)));
    return b.Pack(b.Take(b.Ir().Binary(IrOp::Multiply, quotient, b.Operand(0, 1))));
}

// Double 멤버를 픽셀 world 위치에 더한다(parameter가 1이면 멤버를 그대로 담는다).
material::IrValueId BuildDouble(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId position = b.Take(
        b.Ir().Swizzle(Vector(b, 4, IrParameterKind::DoubleVector, PositionValues), FirstTwo));
    if (item.parameter != 0) {
        return b.Pack(position);
    }

    return b.Pack(b.Take(b.Ir().Binary(IrOp::Add, b.Typed(0, 2, IrScalar::Double), position)));
}

material::IrValueId BuildCollectionScalar(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    const material::IrValueId vector =
        b.Take(b.Ir().CollectionValue(FirstCollection, 1, FirstCollectionVectors));
    return b.Pack(b.Take(b.Ir().Binary(IrOp::Multiply, b.Component(vector, 0), b.Operand(0, 1))));
}

material::IrValueId BuildCollectionVector(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    const material::IrValueId vector =
        b.Take(b.Ir().CollectionValue(FirstCollection, 2, FirstCollectionVectors));
    return b.Pack(b.Take(b.Ir().Binary(IrOp::Add, vector, b.Operand(0, VectorComponents))));
}

// 컬렉션 둘(cbuffer 둘)과 파라미터 하나다.
material::IrValueId BuildCollectionPair(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    const material::IrValueId first =
        b.Take(b.Ir().CollectionValue(FirstCollection, 1, FirstCollectionVectors));
    const material::IrValueId second =
        b.Take(b.Ir().CollectionValue(SecondCollection, 3, SecondCollectionVectors));
    const material::IrValueId both = b.Take(b.Ir().Append(b.Take(b.Ir().Swizzle(first, FirstTwo)),
                                                          b.Take(b.Ir().Swizzle(second, LastTwo))));
    return b.Pack(b.Take(
        b.Ir().Binary(IrOp::Multiply, both, Vector(b, 2, IrParameterKind::Vector, VectorValues))));
}

material::IrValueId BuildProfile(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.Pack(
        b.Take(b.Ir().Append(b.Take(b.Ir().SubsurfaceProfile(Profile)), b.Operand(0, 1))));
}

material::IrValueId BuildToonProfile(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.Pack(b.Take(b.Ir().Append(b.Take(b.Ir().ToonProfile(Profile)), b.Operand(0, 1))));
}

material::IrValueId BuildSpecularProfile(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.Pack(b.Take(b.Ir().Append(b.Take(b.Ir().SpecularProfile(Profile)), b.Operand(0, 1))));
}

const WarpCase ConstantCases[] = {
    {.name = "Parameter.scalar", .op = IrOp::Parameter, .build = BuildScalar},
    {.name = "Parameter.vector", .op = IrOp::Parameter, .build = BuildVector},
    {.name = "Parameter.packed", .op = IrOp::Parameter, .build = BuildPacked},
    {.name = "Parameter.expression", .op = IrOp::Parameter, .build = BuildExpression},
    {.name = "Parameter.double.add",
     .op = IrOp::Parameter,
     .scalar = IrScalar::Double,
     .build = BuildDouble},
    {.name = "Parameter.double.value",
     .op = IrOp::Parameter,
     .scalar = IrScalar::Double,
     .build = BuildDouble,
     .parameter = 1},
    {.name = "CollectionValue.scalar", .op = IrOp::CollectionValue, .build = BuildCollectionScalar},
    {.name = "CollectionValue.vector", .op = IrOp::CollectionValue, .build = BuildCollectionVector},
    {.name = "CollectionValue.pair", .op = IrOp::CollectionValue, .build = BuildCollectionPair},
    {.name = "SubsurfaceProfile.default", .op = IrOp::SubsurfaceProfile, .build = BuildProfile},
    {.name = "SubsurfaceProfile.row",
     .op = IrOp::SubsurfaceProfile,
     .build = BuildProfile,
     .profileRow = ProfileRow},
    {.name = "ToonProfile.default", .op = IrOp::ToonProfile, .build = BuildToonProfile},
    {.name = "SpecularProfile.default", .op = IrOp::SpecularProfile, .build = BuildSpecularProfile},
};

} // namespace warp_constant_cases_file

Span<const WarpCase> WarpConstantCases() noexcept {
    return warp_constant_cases_file::ConstantCases;
}

} // namespace rocks::bake_material_warp
