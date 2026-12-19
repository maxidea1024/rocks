#pragma once

#include <MaterialCompiler/MaterialIrOp.h>
#include <MaterialCompiler/MaterialIrType.h>

// WARP 대조 경우 표가 덮어야 할 (연산, 스칼라 종류) 쌍 하나다(Docs/Design/Ignis 14.9.2절 IG4a2c
// "덮기"). 덮기 시험은 연산 번호가 아니라 이 쌍으로 센다 — Float 경우가 번호를 덮어도 Double 판이
// 따로 대조되게 한다.
namespace rocks::bake_material_warp {

struct WarpCoverage {
    material::IrOp op = material::IrOp::Constant;
    material::IrScalar scalar = material::IrScalar::Float;
};

} // namespace rocks::bake_material_warp
