#pragma once

#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::bake_surface {

// 표면 채널이 읽는 번역 모듈의 결과 값이다(Docs/Design/Ignis 14.9.9절 "계획"). 모듈에 그 결과가
// 없으면 NoIrValue다(채널 식이 UE 미연결 기본값을 쓴다: 색 0, 불투명도 1, 노멀 (0, 0, 1)).
struct BakeSurfaceRoots {
    material::IrValueId baseColor = material::NoIrValue;
    material::IrValueId emissive = material::NoIrValue;
    material::IrValueId normal = material::NoIrValue;
    material::IrValueId shadingModel = material::NoIrValue;
    material::IrValueId opacity = material::NoIrValue;
    material::IrValueId opacityMask = material::NoIrValue;
};

} // namespace rocks::bake_surface
