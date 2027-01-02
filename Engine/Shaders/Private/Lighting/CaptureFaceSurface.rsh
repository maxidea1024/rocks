// 반사 캡처와 하늘빛 캡처의 면을 그릴 때 표면을 거친 확산으로 바꾼다(Docs/Design/Renderer 30.3절, UE
// RenderingReflectionCaptureMask — BasePassPixelShader.usf:1284–1289). 캡처는 한 자리에서 한 번 찍어 모든 방향에서 읽으므로,
// 보는 방향에 따라 달라지는 반사광을 담지 않는다. 대신 반사광의 몫을 확산광에 더한다.
//
// Deferred 조명 pass가 GBuffer를 해독한 뒤 부른다. Forward+는 Lighting/ForwardLighting.rsh의 ForwardShadingParameters와
// Layered/LayeredForwardLighting.rsh의 ApplyCaptureFaceToSlab에 같은 식이 있다. 식을 고치면 그 둘도 고친다.
//
// View 상수, ShadingParameters, (LAYERED_SLAB_SHADING이면) Layered/LayeredSurfaceTypes.rsh를 먼저 넣어야 한다.
#pragma once

static const float CaptureFaceRoughDiffuseScale = 0.45;

bool IsCaptureFaceView() {
    return reflectionCaptureParameters.x != 0u;
}

void ApplyCaptureFaceSurface(inout ShadingParameters shading) {
    shading.diffuseColor += CaptureFaceRoughDiffuseScale * shading.f0;
    shading.f0 = float3(0.0, 0.0, 0.0);
    shading.f90 = 0.0;
    shading.roughness = 1.0;
    shading.alpha = RoughnessToAlpha(1.0);
}

#if LAYERED_SLAB_SHADING
// 캡처의 면이 아니면 아무 일도 하지 않는다.
void ApplyCaptureFaceToLayeredSlab(inout LayeredSlab slab) {
    if (IsCaptureFaceView()) {
        slab.diffuseAlbedo += CaptureFaceRoughDiffuseScale * LayeredGlintMean(slab) * slab.f0;
        slab.f0 = float3(0.0, 0.0, 0.0);
        slab.roughness = 1.0;
        slab.state &= ~(LayeredStateHaze | LayeredStateAnisotropy | LayeredStateGlint | LayeredStateSpecularProfile);
        slab.simpleClearCoat = false;
        slab.hazeWeight = 0.0;
    }
}
#endif
