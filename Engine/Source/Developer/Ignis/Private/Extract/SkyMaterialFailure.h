#pragma once

#include <Base/Types.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::bake_extract {

// 하늘을 찍는 도중에 평가하지 못한 sky 재질이다.
struct SkyMaterialFailure {
    // ExtractState::skyMaterials 번호다.
    uint32 material = 0;
    // 실패한 값이다(없으면 NoIrValue).
    material::IrValueId value = material::NoIrValue;
};

} // namespace rocks::bake_extract
