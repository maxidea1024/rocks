#pragma once

#include <Base/Types.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::bake_surface {

// 평가 실패 하나다(계약 위반 — IGN033 detail 3).
struct BakeSurfaceFailure {
    // 실패한 묶음 번호와 값 번호다(값을 모르면 NoIrValue).
    uint32 batch = 0;
    material::IrValueId value = material::NoIrValue;
};

} // namespace rocks::bake_surface
