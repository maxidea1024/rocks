// 깊이만 그리는 view의 고정 기능 칸이 그리는 섹션을 가린다(Docs/Design/Polyte 5.8절). 하드웨어 그리기(PolyteListCorner.rsh)와
// 가상 그림자의 소프트웨어 래스터(PolyteVirtualShadowRaster.rsf)가 함께 쓴다. polyteBinRemap을 선언하는 파라미터 묶음을 먼저
// include한다.
#pragma once

#include "/Engine/Shared/PolyteShadingLayout.h"
#include "/Engine/Shared/PolyteVisibilityLayout.h"

// 머티리얼이 깊이를 정하는 섹션이라도 이 pass에 머티리얼 셰이더가 없으면 polyteBinRemap이 0이고 여기서 그린다.
bool IsPolyteListSection(uint state) {
    const bool material = (state & PolyteSectionMaterialRaster) != 0u;
    const bool fixedColumn = !material || polyteBinRemap[state >> PolyteSectionBinShift] == 0u;
    return (state & PolyteSectionHidden) == 0u && fixedColumn;
}
