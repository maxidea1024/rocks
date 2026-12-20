#include "BakeMaterialWarpCaseBuilder.h"
#include "BakeMaterialWarpCases.h"

#include <MaterialCompiler/MaterialIrOp.h>
#include <MaterialCompiler/MaterialIrTextureSample.h>

// Double 묶음 경우 표다(Docs/Design/Ignis 14.9.2절 IG4a2c "시험 목록" Double): 원문 생성기
// DoubleFunction이 내는 연산 전부와 AddressDemote(Clamp·Wrap·Mirror)다. DoubleFunction 연산은
// Negate·Abs·Floor·Ceil·Round·Truncate·Add·Subtract·Multiply·Divide·Min·Max·Select와 비교
// 여섯이다. 입력은 버퍼 world 위치(tile·offset)와 Double 상수다.
// 산술은 tile 경계(±1,048,576 cm) 양쪽 값, 비교·Select는 경계에서 떨어진 값이다. 오차는
// Multiply·Divide만 (b) 묶음이고 나머지는 0이다(CPU가 MaterialDouble.rsh float 식을 그대로 옮겼다 —
// 개정 40). Double Frac·Saturate·Sign은 DoubleFunction에 없어 만들지 않는다.
namespace rocks::bake_material_warp {

namespace warp_double_cases_file {

using material::IrOp;
using material::IrScalar;

// tile 크기(MaterialDouble.rsh MaterialDoubleTileSize)의 반(정규화 경계)이다.
constexpr float HalfTile = 1048576.0f;
// 경계 근처 offset의 걸음이다(2^20 아래 float 간격 1/16의 배수 — 0.5 소수가 나오지 않아 Round가
// 동률을 만나지 않는다).
constexpr float BoundaryStep = 0.1875f;
constexpr uint32 BoundarySteps = 5;
// 경계에서 떨어진 offset 식이다(0.375 · n + 0.0625 — 소수부가 0.5가 아니다).
constexpr float AwayStep = 0.375f;
constexpr float AwayBias = 0.0625f;
constexpr float AwayComponentStep = 1.25f;
constexpr int32 AwayCenter = 32;
// tile 값 셋(−1, 0, 1)의 수다.
constexpr uint32 TileChoices = 3;
// Double 상수 경우의 상수다(tile 1 + 경계 근처 — 런타임 상수 분할이 tile 1을 고른다).
constexpr double ConstantAddend = 3145727.8125;
// 성분 둘씩 나누기의 피연산자 성분 수다(Double 담기는 성분 둘까지).
constexpr uint8 DoubleComponents = 2;
// AddressDemote 즉시값(성분마다 2 bit)이다.
constexpr uint64 BothClamp =
    material::IrAddressModeClamp | (material::IrAddressModeClamp << material::IrAddressModeBits);
constexpr uint64 BothWrap =
    material::IrAddressModeWrap | (material::IrAddressModeWrap << material::IrAddressModeBits);
constexpr uint64 BothMirror =
    material::IrAddressModeMirror | (material::IrAddressModeMirror << material::IrAddressModeBits);
constexpr uint64 WrapThenClamp =
    material::IrAddressModeWrap | (material::IrAddressModeClamp << material::IrAddressModeBits);

float TileOf(uint32 pixel, uint32 component) noexcept {
    return static_cast<float>(static_cast<int32>((pixel + component) % TileChoices) - 1);
}

// 산술용: 짝수 칸은 경계 근처(±(2^20 − 걸음)), 홀수 칸은 작은 값이다.
void FillBoundary(const WarpCase& item, WarpInputs& inputs) noexcept {
    (void)item;
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        for (uint32 component = 0; component < WarpWorldComponents; ++component) {
            const uint32 index = pixel + component;
            const float sign = (index / 2) % 2 == 0 ? 1.0f : -1.0f;
            const float near =
                sign * (HalfTile - BoundaryStep * static_cast<float>(index % BoundarySteps + 1));
            const float small =
                AwayStep * static_cast<float>(static_cast<int32>(pixel) - AwayCenter) + AwayBias +
                AwayComponentStep * static_cast<float>(component);
            inputs.pixels[pixel][WarpWorldTileFloat + component] = TileOf(pixel, component);
            inputs.pixels[pixel][WarpWorldOffsetFloat + component] = index % 2 == 0 ? near : small;
        }
    }
}

// 비교·Select용: offset은 경계에서 떨어진 작은 값이고, 넷째 칸마다 성분 1을 성분 0과(셋째 칸마다
// 성분 2를 성분 1과) 같게 둔다(같음 비교가 참인 칸).
void FillAway(const WarpCase& item, WarpInputs& inputs) noexcept {
    (void)item;
    constexpr uint32 EqualFirstEvery = 4;
    constexpr uint32 EqualSecondEvery = 3;
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        float* values = inputs.pixels[pixel];
        for (uint32 component = 0; component < WarpWorldComponents; ++component) {
            values[WarpWorldTileFloat + component] = TileOf(pixel, component);
            values[WarpWorldOffsetFloat + component] =
                AwayStep * static_cast<float>(static_cast<int32>(pixel) - AwayCenter) + AwayBias +
                AwayComponentStep * static_cast<float>(component);
        }

        if (pixel % EqualFirstEvery == EqualFirstEvery - 1) {
            values[WarpWorldTileFloat + 1] = values[WarpWorldTileFloat];
            values[WarpWorldOffsetFloat + 1] = values[WarpWorldOffsetFloat];
        }

        if (pixel % EqualSecondEvery == EqualSecondEvery - 1) {
            values[WarpWorldTileFloat + 2] = values[WarpWorldTileFloat + 1];
            values[WarpWorldOffsetFloat + 2] = values[WarpWorldOffsetFloat + 1];
        }
    }
}

// world 위치 + Double 상수다(IrBuilder는 Double을 접지 않는다).
material::IrValueId BuildConstantAdd(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const double addend[] = {ConstantAddend, -ConstantAddend};
    const material::IrValueId constant =
        b.Take(b.Ir().DoubleConstant(Span<const double>(addend, DoubleComponents)));
    const material::IrValueId x = b.Typed(0, DoubleComponents, IrScalar::Double);
    return b.Pack(b.Take(b.Ir().Binary(IrOp::Add, x, constant)));
}

// 조건(피연산자 2 > 0)으로 Double 둘 가운데 하나를 고른다.
material::IrValueId BuildDoubleSelect(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId condition = b.Typed(2, DoubleComponents, IrScalar::Bool);
    const material::IrValueId x = b.Typed(0, DoubleComponents, IrScalar::Double);
    const material::IrValueId y = b.Typed(1, DoubleComponents, IrScalar::Double);
    return b.Pack(b.Take(b.Ir().Select(condition, x, y)));
}

// world 위치 성분 둘을 주소 모드(parameter)대로 Float로 낮춘다.
material::IrValueId BuildAddressDemote(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId x = b.Typed(0, DoubleComponents, IrScalar::Double);
    return b.Pack(b.Take(b.Ir().AddressDemote(x, static_cast<uint32>(item.parameter))));
}

#define IGNIS_WARP_DOUBLE(caseName, caseOp, function, filler, caseTolerance)                       \
    {.name = caseName,                                                                             \
     .op = caseOp,                                                                                 \
     .scalar = IrScalar::Double,                                                                   \
     .build = function,                                                                            \
     .components = DoubleComponents,                                                               \
     .tolerance = caseTolerance,                                                                   \
     .fill = filler}

const WarpCase DoubleCases[] = {
    IGNIS_WARP_DOUBLE("Negate.double", IrOp::Negate, BuildWarpUnary, FillBoundary, WarpExact),
    IGNIS_WARP_DOUBLE("Abs.double", IrOp::Abs, BuildWarpUnary, FillBoundary, WarpExact),
    IGNIS_WARP_DOUBLE("Floor.double", IrOp::Floor, BuildWarpUnary, FillBoundary, WarpExact),
    IGNIS_WARP_DOUBLE("Ceil.double", IrOp::Ceil, BuildWarpUnary, FillBoundary, WarpExact),
    IGNIS_WARP_DOUBLE("Round.double", IrOp::Round, BuildWarpUnary, FillBoundary, WarpExact),
    IGNIS_WARP_DOUBLE("Truncate.double", IrOp::Truncate, BuildWarpUnary, FillBoundary, WarpExact),
    IGNIS_WARP_DOUBLE("Add.double", IrOp::Add, BuildWarpBinary, FillBoundary, WarpExact),
    IGNIS_WARP_DOUBLE("Add.double.constant", IrOp::Add, BuildConstantAdd, FillBoundary, WarpExact),
    IGNIS_WARP_DOUBLE("Subtract.double", IrOp::Subtract, BuildWarpBinary, FillBoundary, WarpExact),
    IGNIS_WARP_DOUBLE("Multiply.double", IrOp::Multiply, BuildWarpBinary, FillBoundary,
                      WarpExpanded),
    IGNIS_WARP_DOUBLE("Divide.double", IrOp::Divide, BuildWarpBinary, FillBoundary, WarpExpanded),
    IGNIS_WARP_DOUBLE("Min.double", IrOp::Min, BuildWarpBinary, FillBoundary, WarpExact),
    IGNIS_WARP_DOUBLE("Max.double", IrOp::Max, BuildWarpBinary, FillBoundary, WarpExact),
    IGNIS_WARP_DOUBLE("Equals.double", IrOp::Equals, BuildWarpBinary, FillAway, WarpExact),
    IGNIS_WARP_DOUBLE("NotEquals.double", IrOp::NotEquals, BuildWarpBinary, FillAway, WarpExact),
    IGNIS_WARP_DOUBLE("GreaterThan.double", IrOp::GreaterThan, BuildWarpBinary, FillAway,
                      WarpExact),
    IGNIS_WARP_DOUBLE("GreaterThanOrEquals.double", IrOp::GreaterThanOrEquals, BuildWarpBinary,
                      FillAway, WarpExact),
    IGNIS_WARP_DOUBLE("LessThan.double", IrOp::LessThan, BuildWarpBinary, FillAway, WarpExact),
    IGNIS_WARP_DOUBLE("LessThanOrEquals.double", IrOp::LessThanOrEquals, BuildWarpBinary, FillAway,
                      WarpExact),
    IGNIS_WARP_DOUBLE("Select.double", IrOp::Select, BuildDoubleSelect, FillAway, WarpExact),
    {.name = "AddressDemote.clamp",
     .op = IrOp::AddressDemote,
     .scalar = IrScalar::Double,
     .build = BuildAddressDemote,
     .fill = FillBoundary,
     .parameter = BothClamp},
    {.name = "AddressDemote.wrap",
     .op = IrOp::AddressDemote,
     .scalar = IrScalar::Double,
     .build = BuildAddressDemote,
     .fill = FillBoundary,
     .parameter = BothWrap},
    {.name = "AddressDemote.mirror",
     .op = IrOp::AddressDemote,
     .scalar = IrScalar::Double,
     .build = BuildAddressDemote,
     .fill = FillBoundary,
     .parameter = BothMirror},
    {.name = "AddressDemote.mixed",
     .op = IrOp::AddressDemote,
     .scalar = IrScalar::Double,
     .build = BuildAddressDemote,
     .fill = FillBoundary,
     .parameter = WrapThenClamp},
};

#undef IGNIS_WARP_DOUBLE

} // namespace warp_double_cases_file

Span<const WarpCase> WarpDoubleCases() noexcept {
    return warp_double_cases_file::DoubleCases;
}

} // namespace rocks::bake_material_warp
