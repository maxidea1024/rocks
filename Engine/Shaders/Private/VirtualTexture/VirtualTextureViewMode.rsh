// 보기 모드 Virtual Texture Residency와 Virtual Texture Pages의 색이다(Docs/Design/VirtualTexture 9.1.5절). 장면 색을 내는
// 머티리얼 pass가 머티리얼을 모두 계산한 뒤에 장면 색을 바꾼다. 가상 텍스처를 읽지 않는 머티리얼도 부른다. View 상수와
// 머티리얼 원문 뒤에 include한다.
//
// 사용 예:
//   if (IsVirtualTextureViewMode()) {
//       sceneColor = float4(MaterialVirtualTextureViewColor() * preExposure, 0.0);
//   }
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/Common/ViewModeIds.rsh"
#include "/Engine/Shared/VirtualTextureViewColors.h"

bool IsVirtualTextureViewMode() {
    return viewMode == ViewModeVirtualTextureResidency || viewMode == ViewModeVirtualTexturePages;
}

float3 VirtualTextureViewColorOf(float values[3]) {
    return float3(values[0], values[1], values[2]);
}

// 이 픽셀의 색이다(노출 전). IsVirtualTextureViewMode가 참일 때만 뜻이 있다.
float3 MaterialVirtualTextureViewColor() {
    float3 color = VirtualTextureViewColorOf(VirtualTextureUnreadColor);
#if MATERIAL_USES_VIRTUAL_TEXTURE
    const MaterialVirtualTextureView view = materialVirtualTextureState.view;
    if (view.count != 0u) {
        if (viewMode == ViewModeVirtualTextureResidency) {
            color = VirtualTextureViewColorOf(
                VirtualTextureResidencyColors[min(view.difference, VirtualTextureResidencyColorCount - 1u)]);
        } else if (view.valid) {
            color = VirtualTextureViewColorOf(VirtualTextureLevelColors[view.level % VirtualTextureLevelColorCount]) *
                    (view.border ? VirtualTexturePageBorderScale : 1.0);
        } else {
            color = float3(0.0, 0.0, 0.0);
        }
    }
#endif
    return color;
}
