// 가상 텍스처의 페이지를 그리는 pass가 머티리얼 문맥에 주는 값이다(Docs/Design/VirtualTexture 6.1절, 6.3절 — 공급
// 기능 RUNTIME_VIRTUAL_TEXTURE). BasePass/MaterialPassSupply.rsh가 이 기능을 켠 pass에서만 include한다.
#pragma once

#include "/Engine/Generated/RendererShaders/RuntimeVirtualTexturePassConstants.rsh"

// 노드 RuntimeVirtualTextureCustomData다. 에셋의 customMaterialData다.
#define MaterialPassRuntimeVirtualTextureCustomData(c) runtimeVirtualTextureCustomData

// 노드 RuntimeVirtualTextureOutputLevel, OutputDerivative, MaxLevel이다.
#define MATERIAL_PASS_FILL_RUNTIME_VIRTUAL_TEXTURE_FIELDS(inputs)                             \
    (inputs).runtimeVirtualTextureOutputLevel = runtimeVirtualTexturePage.z;                 \
    (inputs).runtimeVirtualTextureOutputDerivative = runtimeVirtualTexturePage.xy;           \
    (inputs).runtimeVirtualTextureMaxLevel = runtimeVirtualTexturePage.w

// 세계 높이(cm)를 볼륨의 높이 범위의 비율로 바꾼다. 읽는 쪽이 되돌린다(7.3절).
float RuntimeVirtualTexturePackHeight(float worldHeight) {
    return saturate((worldHeight - runtimeVirtualTextureHeight.y) * runtimeVirtualTextureHeight.x);
}
