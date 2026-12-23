#include "BakeMaterialWarpCaseBuilder.h"
#include "BakeMaterialWarpCases.h"

#include <MaterialCompiler/MaterialIrOp.h>

// 삼항 묶음 경우 표다(Docs/Design/Ignis 14.9.2절 IG4a2c "시험 목록" 삼항):
// Clamp(x, 아래, 위 — Float·Int·UInt), Lerp(a, b, t), Smoothstep(아래, 위, x)다. 아래 ≤ 위만
// 대조한다(뒤집힌 끝은 원문·평가기가 같은 식이지만 UE 노드가 만들지 않는 값이다).
namespace rocks::bake_material_warp {

namespace warp_ternary_cases_file {

using material::IrOp;
using material::IrScalar;

// 정수 피연산자 범위다(Convert가 정확한 2^24 안).
constexpr float IntegerLimit = 1048576.0f;
constexpr float IntegerBound = 524288.0f;
// Smoothstep 끝 사이가 0에 가까우면 나눗셈이 커진다 — 끝을 띄운다.
constexpr float EdgeGap = 0.5f;

// 피연산자 0·1·2 각각의 범위다.
#define IGNIS_WARP_THREE_RANGES(low0, high0, low1, high1, low2, high2)                             \
    .low = {low0, low1, low2, low0}, .high = {high0, high1, high2, high0}

const WarpCase TernaryCases[] = {
    {.name = "Clamp.float",
     .op = IrOp::Clamp,
     .build = BuildWarpTernary,
     IGNIS_WARP_THREE_RANGES(-4.0f, 4.0f, -2.0f, 0.0f, 0.0f, 2.0f),
     .components = 4},
    {.name = "Clamp.int",
     .op = IrOp::Clamp,
     .scalar = IrScalar::Int,
     .build = BuildWarpTernary,
     IGNIS_WARP_THREE_RANGES(-IntegerLimit, IntegerLimit, -IntegerBound, 0.0f, 0.0f, IntegerBound),
     .integral = true,
     .components = 2},
    {.name = "Clamp.uint",
     .op = IrOp::Clamp,
     .scalar = IrScalar::UInt,
     .build = BuildWarpTernary,
     IGNIS_WARP_THREE_RANGES(0.0f, IntegerLimit, 0.0f, IntegerBound, IntegerBound, IntegerLimit),
     .integral = true,
     .components = 2},
    {.name = "Lerp",
     .op = IrOp::Lerp,
     .build = BuildWarpTernary,
     IGNIS_WARP_THREE_RANGES(-4.0f, 4.0f, -4.0f, 4.0f, -0.5f, 1.5f),
     .components = 4,
     .tolerance = WarpExpanded},
    {.name = "Smoothstep",
     .op = IrOp::Smoothstep,
     .build = BuildWarpTernary,
     IGNIS_WARP_THREE_RANGES(-2.0f, -EdgeGap, EdgeGap, 2.0f, -3.0f, 3.0f),
     .components = 4,
     .tolerance = WarpExpanded},
};

#undef IGNIS_WARP_THREE_RANGES

} // namespace warp_ternary_cases_file

Span<const WarpCase> WarpTernaryCases() noexcept {
    return warp_ternary_cases_file::TernaryCases;
}

} // namespace rocks::bake_material_warp
