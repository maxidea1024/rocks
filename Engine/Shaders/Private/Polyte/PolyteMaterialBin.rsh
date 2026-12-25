// 셰이딩 bin 번호와 머티리얼 깊이를 서로 바꾼다(Docs/Design/Polyte 6.2.2절).
#pragma once

#include "/Engine/Shared/PolyteShadingLayout.h"

// 머티리얼 깊이는 bin 번호의 정확한 배수라 반올림이 값을 바꾸지 않는다.
uint PolyteBinFromMaterialDepth(float depth) {
    return (uint)(depth * float(PolyteShadingBinLimit) + 0.5);
}

float PolyteMaterialDepthOf(uint bin) {
    return float(bin) / float(PolyteShadingBinLimit);
}
