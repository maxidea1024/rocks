#include "BakeMaterialWarpCaseBuilder.h"
#include "BakeMaterialWarpCases.h"

#include <MaterialCompiler/MaterialIrOp.h>

// 구조 묶음 경우 표다(Docs/Design/Ignis 14.9.2절 IG4a2c "시험 목록" 구조): Constant·Splat·Swizzle·
// Append·Convert(종류 쌍 전부)·Select(스칼라·벡터 조건, 종류마다)·Branch·Pending·Extern(문맥 값
// 다섯)·Interpolate·CustomizedUv·PixelNormal.
namespace rocks::bake_material_warp {

namespace warp_structure_cases_file {

using material::IrOp;
using material::IrScalar;

// Convert 경우의 피연산자 성분 수다(Int·UInt·Double 담기는 성분 둘까지).
constexpr uint8 ConvertComponents = 2;
// Float → 정수 Convert의 범위 안 값이다(정의되지 않은 경우는 대조하지 않는다 — 14.9.2절 고정값).
constexpr float ConvertLimit = 1000.0f;
// Double 피연산자 world 위치의 기본 offset 식(양수 — Double → UInt도 범위 안)이다.
constexpr float PositiveWorldBase = 3.0f;
constexpr float PositiveWorldStep = 2.75f;
// Pending 경우의 조건 범위(늘 참 — Pending 쪽을 고르지 않는다)다.
constexpr float AlwaysTrueLow = 1.0f;
constexpr float AlwaysTrueHigh = 2.0f;
// Pending 노드 id다(진단 위치일 뿐이다).
constexpr Guid PendingNode{0x16A2Cu, 1u};
// 보간 경우의 정점 식 배율이다(비선형 — 표본점에서 바로 계산한 값과 다르다).
constexpr float InterpolateScale = 3.0f;
// Preview 성분 수(네 성분 경우의 폭)다.
constexpr uint8 PreviewComponents = 4;
// Constant 경우의 값(서로 다른 부호·크기 — 2의 거듭제곱 분모라 정확)이다.
constexpr float ConstantValues[PreviewComponents] = {0.25f, -1.5f, 3.0f, 0.125f};
// Swizzle 경우의 성분 순서(성분마다 다른 자리)다.
constexpr uint8 SwizzleOrder[PreviewComponents] = {3, 1, 0, 2};
// TexCoord 경우의 채널 둘(버퍼 칸 1의 zw·칸 3의 xy — 첫 칸 밖 채널)이다.
constexpr uint32 TexCoordFirstChannel = 3;
constexpr uint32 TexCoordSecondChannel = 6;

// Double 피연산자 위치를 양수 offset으로 둔다(Double → UInt Convert가 정의된 범위).
void FillPositiveWorld(const WarpCase& item, WarpInputs& inputs) noexcept {
    (void)item;
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        for (uint32 component = 0; component < WarpWorldComponents; ++component) {
            inputs.pixels[pixel][WarpWorldTileFloat + component] = 0.0f;
            inputs.pixels[pixel][WarpWorldOffsetFloat + component] =
                PositiveWorldBase +
                PositiveWorldStep * static_cast<float>(pixel + component * WarpSide);
        }
    }
}

material::IrValueId BuildConstant(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.FloatVector(ConstantValues, PreviewComponents);
}

material::IrValueId BuildSplat(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.Take(b.Ir().Splat(b.Operand(0, 1), PreviewComponents));
}

material::IrValueId BuildSwizzle(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.Take(b.Ir().Swizzle(b.Operand(0, PreviewComponents), SwizzleOrder));
}

material::IrValueId BuildAppend(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.Take(b.Ir().Append(b.Operand(0, 2), b.Operand(1, 2)));
}

// parameter = 대상 종류(IrScalar)다.
material::IrValueId BuildConvert(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId source = b.Typed(0, item.components, item.scalar);
    return b.Pack(b.Take(b.Ir().Convert(source, static_cast<IrScalar>(item.parameter))));
}

// parameter가 0이면 스칼라 조건, 1이면 벡터 조건이다(조건은 피연산자 2 > 0).
material::IrValueId BuildSelect(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const uint8 conditionComponents = item.parameter == 0 ? 1 : item.components;
    const material::IrValueId condition = b.Typed(2, conditionComponents, IrScalar::Bool);
    const material::IrValueId x = b.Typed(0, item.components, item.scalar);
    const material::IrValueId y = b.Typed(1, item.components, item.scalar);
    return b.Pack(b.Take(b.Ir().Select(condition, x, y)));
}

material::IrValueId BuildBranch(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId condition = b.Typed(2, 1, IrScalar::Bool);
    return b.Take(
        b.Ir().Branch(condition, b.Operand(0, item.components), b.Operand(1, item.components)));
}

material::IrValueId BuildPending(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId condition = b.Typed(2, 1, IrScalar::Bool);
    const material::IrValueId pending = b.Take(b.Ir().Pending(
        material::IrFloat(item.components), material::IrPendingKind::UnknownNode, 0, PendingNode));
    return b.Pack(b.Take(b.Ir().Select(condition, b.Operand(0, item.components), pending)));
}

material::IrValueId BuildTexCoord(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.Take(
        b.Ir().Append(b.TexCoord(TexCoordFirstChannel), b.TexCoord(TexCoordSecondChannel)));
}

material::IrValueId BuildVertexColor(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.VertexColor();
}

// parameter = 첫 성분(0·1·2 — 둘 또는 하나를 담는다)이다.
material::IrValueId BuildWorldPosition(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const uint8 first = static_cast<uint8>(item.parameter);
    const uint8 swizzle[] = {first, static_cast<uint8>(first + 1)};
    const uint8 count = first + 1 < WarpWorldComponents ? 2 : 1;
    return b.Pack(b.Take(b.Ir().Swizzle(b.WorldPosition(), Span<const uint8>(swizzle, count))));
}

// parameter = 행이다.
material::IrValueId BuildTangentRow(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    return b.PackRow(b.TangentToWorld(), static_cast<uint32>(item.parameter));
}

material::IrValueId BuildCameraRow(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    return b.PackRow(b.CameraViewToTranslatedWorld(), static_cast<uint32>(item.parameter));
}

// 비선형 정점 식(피연산자 0 × 피연산자 1 × 3, sin)을 보간한다.
material::IrValueId BuildInterpolate(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    const material::IrValueId product = b.Take(b.Ir().Binary(
        IrOp::Multiply, b.Operand(0, 2),
        b.Take(b.Ir().Binary(IrOp::Multiply, b.Operand(1, 2),
                             b.Take(b.Ir().Splat(b.FloatConstant(InterpolateScale), 2))))));
    const material::IrValueId wave = b.Take(b.Ir().Unary(IrOp::Sin, product));
    const material::IrValueId vertex = b.Take(b.Ir().Append(product, wave));
    return b.Take(b.Ir().Interpolate(vertex));
}

// CustomizedUv 결과 둘(비선형 정점 식)을 픽셀 TexCoord 0·1로 읽는다(보간 모드).
material::IrValueId BuildCustomizedUv(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    const material::IrValueId first =
        b.Take(b.Ir().Binary(IrOp::Multiply, b.TexCoord(0), b.TexCoord(1)));
    const material::IrValueId second = b.Take(b.Ir().Unary(IrOp::Sin, b.TexCoord(2)));
    b.AddResult(material::IrEntry::Vertex, "CustomizedUv0", first);
    b.AddResult(material::IrEntry::Vertex, "CustomizedUv1", second);
    return b.Take(b.Ir().Append(b.TexCoord(0), b.TexCoord(1)));
}

// Normal 결과(정규화한 피연산자 0)를 PixelNormal로 읽는다(traits tangentSpaceNormal 거짓 —
// TwoSidedSign 곱 없음).
material::IrValueId BuildPixelNormal(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    b.AddResult(material::IrEntry::Normal, "Normal",
                b.Take(b.Ir().Unary(IrOp::Normalize, b.Operand(0, 3))));
    const material::IrValueId normal = b.PixelNormal();
    return b.Pack(b.Take(b.Ir().Binary(IrOp::Add, normal, b.Operand(1, 3))));
}

constexpr uint64 ToFloat = static_cast<uint64>(IrScalar::Float);
constexpr uint64 ToInt = static_cast<uint64>(IrScalar::Int);
constexpr uint64 ToUInt = static_cast<uint64>(IrScalar::UInt);
constexpr uint64 ToBool = static_cast<uint64>(IrScalar::Bool);
constexpr uint64 ToDouble = static_cast<uint64>(IrScalar::Double);
constexpr uint64 ScalarCondition = 0;
constexpr uint64 VectorCondition = 1;

const WarpCase StructureCases[] = {
    {.name = "Constant", .op = IrOp::Constant, .build = BuildConstant},
    {.name = "Splat", .op = IrOp::Splat, .build = BuildSplat},
    {.name = "Swizzle", .op = IrOp::Swizzle, .build = BuildSwizzle},
    {.name = "Append", .op = IrOp::Append, .build = BuildAppend},
    // Convert: 원천 종류 × 대상 종류(같은 종류 제외)다.
    {.name = "Convert.float.int",
     .op = IrOp::Convert,
     .build = BuildConvert,
     IGNIS_WARP_FLOAT_RANGE(-ConvertLimit, ConvertLimit),
     .components = ConvertComponents,
     .parameter = ToInt},
    {.name = "Convert.float.uint",
     .op = IrOp::Convert,
     .build = BuildConvert,
     IGNIS_WARP_FLOAT_RANGE(0.0f, ConvertLimit),
     .components = ConvertComponents,
     .parameter = ToUInt},
    {.name = "Convert.float.bool",
     .op = IrOp::Convert,
     .build = BuildConvert,
     .components = ConvertComponents,
     .parameter = ToBool},
    {.name = "Convert.float.double",
     .op = IrOp::Convert,
     .build = BuildConvert,
     .components = ConvertComponents,
     .tolerance = WarpExpanded,
     .parameter = ToDouble},
    {.name = "Convert.int.float",
     .op = IrOp::Convert,
     .scalar = IrScalar::Int,
     .build = BuildConvert,
     IGNIS_WARP_FLOAT_RANGE(-ConvertLimit, ConvertLimit),
     .integral = true,
     .components = ConvertComponents,
     .parameter = ToFloat},
    {.name = "Convert.int.uint",
     .op = IrOp::Convert,
     .scalar = IrScalar::Int,
     .build = BuildConvert,
     IGNIS_WARP_FLOAT_RANGE(-ConvertLimit, ConvertLimit),
     .integral = true,
     .components = ConvertComponents,
     .parameter = ToUInt},
    {.name = "Convert.int.bool",
     .op = IrOp::Convert,
     .scalar = IrScalar::Int,
     .build = BuildConvert,
     IGNIS_WARP_FLOAT_RANGE(-2.0f, 2.0f),
     .integral = true,
     .components = ConvertComponents,
     .parameter = ToBool},
    {.name = "Convert.int.double",
     .op = IrOp::Convert,
     .scalar = IrScalar::Int,
     .build = BuildConvert,
     IGNIS_WARP_FLOAT_RANGE(-ConvertLimit, ConvertLimit),
     .integral = true,
     .components = ConvertComponents,
     .tolerance = WarpExpanded,
     .parameter = ToDouble},
    {.name = "Convert.uint.float",
     .op = IrOp::Convert,
     .scalar = IrScalar::UInt,
     .build = BuildConvert,
     IGNIS_WARP_FLOAT_RANGE(0.0f, ConvertLimit),
     .integral = true,
     .components = ConvertComponents,
     .parameter = ToFloat},
    {.name = "Convert.uint.int",
     .op = IrOp::Convert,
     .scalar = IrScalar::UInt,
     .build = BuildConvert,
     IGNIS_WARP_FLOAT_RANGE(0.0f, ConvertLimit),
     .integral = true,
     .components = ConvertComponents,
     .parameter = ToInt},
    {.name = "Convert.uint.bool",
     .op = IrOp::Convert,
     .scalar = IrScalar::UInt,
     .build = BuildConvert,
     IGNIS_WARP_FLOAT_RANGE(0.0f, 2.0f),
     .integral = true,
     .components = ConvertComponents,
     .parameter = ToBool},
    {.name = "Convert.uint.double",
     .op = IrOp::Convert,
     .scalar = IrScalar::UInt,
     .build = BuildConvert,
     IGNIS_WARP_FLOAT_RANGE(0.0f, ConvertLimit),
     .integral = true,
     .components = ConvertComponents,
     .tolerance = WarpExpanded,
     .parameter = ToDouble},
    {.name = "Convert.bool.float",
     .op = IrOp::Convert,
     .scalar = IrScalar::Bool,
     .build = BuildConvert,
     .components = ConvertComponents,
     .parameter = ToFloat},
    {.name = "Convert.bool.int",
     .op = IrOp::Convert,
     .scalar = IrScalar::Bool,
     .build = BuildConvert,
     .components = ConvertComponents,
     .parameter = ToInt},
    {.name = "Convert.bool.uint",
     .op = IrOp::Convert,
     .scalar = IrScalar::Bool,
     .build = BuildConvert,
     .components = ConvertComponents,
     .parameter = ToUInt},
    {.name = "Convert.bool.double",
     .op = IrOp::Convert,
     .scalar = IrScalar::Bool,
     .build = BuildConvert,
     .components = ConvertComponents,
     .tolerance = WarpExpanded,
     .parameter = ToDouble},
    {.name = "Convert.double.float",
     .op = IrOp::Convert,
     .scalar = IrScalar::Double,
     .build = BuildConvert,
     .components = ConvertComponents,
     .tolerance = WarpExpanded,
     .fill = FillPositiveWorld,
     .parameter = ToFloat},
    {.name = "Convert.double.int",
     .op = IrOp::Convert,
     .scalar = IrScalar::Double,
     .build = BuildConvert,
     .components = ConvertComponents,
     .fill = FillPositiveWorld,
     .parameter = ToInt},
    {.name = "Convert.double.uint",
     .op = IrOp::Convert,
     .scalar = IrScalar::Double,
     .build = BuildConvert,
     .components = ConvertComponents,
     .fill = FillPositiveWorld,
     .parameter = ToUInt},
    {.name = "Convert.double.bool",
     .op = IrOp::Convert,
     .scalar = IrScalar::Double,
     .build = BuildConvert,
     .components = ConvertComponents,
     .fill = FillPositiveWorld,
     .parameter = ToBool},
    // Select: 스칼라·벡터 조건, 종류마다다.
    {.name = "Select.float.scalar",
     .op = IrOp::Select,
     .build = BuildSelect,
     .components = 4,
     .parameter = ScalarCondition},
    {.name = "Select.float.vector",
     .op = IrOp::Select,
     .build = BuildSelect,
     .components = 4,
     .parameter = VectorCondition},
    {.name = "Select.int",
     .op = IrOp::Select,
     .scalar = IrScalar::Int,
     .build = BuildSelect,
     IGNIS_WARP_FLOAT_RANGE(-ConvertLimit, ConvertLimit),
     .integral = true,
     .components = 2,
     .parameter = VectorCondition},
    {.name = "Select.uint",
     .op = IrOp::Select,
     .scalar = IrScalar::UInt,
     .build = BuildSelect,
     IGNIS_WARP_FLOAT_RANGE(0.0f, ConvertLimit),
     .integral = true,
     .components = 2,
     .parameter = VectorCondition},
    {.name = "Select.bool",
     .op = IrOp::Select,
     .scalar = IrScalar::Bool,
     .build = BuildSelect,
     .components = 4,
     .parameter = VectorCondition},
    {.name = "Branch", .op = IrOp::Branch, .build = BuildBranch, .components = 4},
    {.name = "Pending",
     .op = IrOp::Pending,
     .build = BuildPending,
     .low = {WarpDefaultLow, WarpDefaultLow, AlwaysTrueLow, WarpDefaultLow},
     .high = {WarpDefaultHigh, WarpDefaultHigh, AlwaysTrueHigh, WarpDefaultHigh},
     .components = 3},
    // Extern: 하네스가 채우는 문맥 값 다섯(행렬은 행마다 — 14.9.2절 IG4a2c "Preview에 담기").
    {.name = "Extern.TexCoord", .op = IrOp::Extern, .build = BuildTexCoord},
    {.name = "Extern.VertexColor", .op = IrOp::Extern, .build = BuildVertexColor},
    {.name = "Extern.WorldPosition.xy",
     .op = IrOp::Extern,
     .build = BuildWorldPosition,
     .tolerance = WarpExpanded,
     .parameter = 0},
    {.name = "Extern.WorldPosition.z",
     .op = IrOp::Extern,
     .build = BuildWorldPosition,
     .tolerance = WarpExpanded,
     .parameter = 2},
    {.name = "Extern.TangentToWorld.row0",
     .op = IrOp::Extern,
     .build = BuildTangentRow,
     .fill = FillWarpMatrices,
     .parameter = 0},
    {.name = "Extern.TangentToWorld.row1",
     .op = IrOp::Extern,
     .build = BuildTangentRow,
     .fill = FillWarpMatrices,
     .parameter = 1},
    {.name = "Extern.TangentToWorld.row2",
     .op = IrOp::Extern,
     .build = BuildTangentRow,
     .fill = FillWarpMatrices,
     .parameter = 2},
    {.name = "Extern.CameraViewToTranslatedWorld.row0",
     .op = IrOp::Extern,
     .build = BuildCameraRow,
     .fill = FillWarpMatrices,
     .parameter = 0},
    {.name = "Extern.CameraViewToTranslatedWorld.row1",
     .op = IrOp::Extern,
     .build = BuildCameraRow,
     .fill = FillWarpMatrices,
     .parameter = 1},
    {.name = "Extern.CameraViewToTranslatedWorld.row2",
     .op = IrOp::Extern,
     .build = BuildCameraRow,
     .fill = FillWarpMatrices,
     .parameter = 2},
    {.name = "Extern.CameraViewToTranslatedWorld.row3",
     .op = IrOp::Extern,
     .build = BuildCameraRow,
     .fill = FillWarpMatrices,
     .parameter = 3},
    // 정점 단계: 보간 값·CustomizedUv(보간 모드 판도)·PixelNormal 두 번 평가다.
    {.name = "Interpolate",
     .op = IrOp::Interpolate,
     .build = BuildInterpolate,
     .tolerance = WarpExpanded,
     .interpolated = true},
    {.name = "Extern.CustomizedUv",
     .op = IrOp::Extern,
     .build = BuildCustomizedUv,
     .tolerance = WarpExpanded,
     .interpolated = true},
    {.name = "Extern.PixelNormal",
     .op = IrOp::Extern,
     .build = BuildPixelNormal,
     .tolerance = WarpExpanded},
};

} // namespace warp_structure_cases_file

Span<const WarpCase> WarpStructureCases() noexcept {
    return warp_structure_cases_file::StructureCases;
}

} // namespace rocks::bake_material_warp
