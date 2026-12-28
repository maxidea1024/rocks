// slab closure의 간접 확산 색이다(Docs/Design/LayeredSurface 8.7절, Renderer 30.7.6절 RS7e5c). 하늘빛(LayeredSlabSky.rsh)과
// 구운 조명(LayeredStaticLighting.rsh)이 같은 색을 쓴다. 자원을 읽지 않는다.
#pragma once

#include "/Engine/Private/Layered/LayeredClosureSurface.rsh"
#include "/Engine/Private/Layered/LayeredOperators.rsh"
#include "/Engine/Private/Layered/LayeredVolumeAlbedo.rsh"
#include "/Engine/Private/Shading/IndirectDiffuse.rsh"

// 앞면이 받은 확산광에 곱하는 색이다. shading은 이 closure의 값이고 NoV는 위 법선으로 잰다. 뒷면(양면 wrap)은 부르는 쪽이
// 더한다.
float3 LayeredIndirectDiffuseColor(ShadingParameters shading, LayeredSlab slab, float NoV) {
    float3 color = shading.diffuseColor;
    if (shading.shadingModel == ShadingModelClearCoat) {
        color = SkyLightingSurfaceColors(shading, shading.roughness, NoV, true).diffuse;
    } else if (LayeredScatterKind(slab.state) == LayeredScatterSimpleVolume) {
        // 표는 반구 전체의 응답이고 SH 확산은 cos 가중이라 2를 곱한다. 부피가 확산 표면보다 밝아지지 않게 자른다.
        const float3 meanFreePath = slab.meanFreePath * LayeredCentimeterToMeter;
        float3 volume = 2.0 * LayeredVolumeEnvironmentAlbedo(shading.diffuseColor, meanFreePath);
        const float largest = max(volume.r, max(volume.g, volume.b));
        const float limit = max(color.r, max(color.g, color.b));
        volume *= limit < largest ? limit / max(largest, 1.0e-6) : 1.0;
        color = lerp(color, volume, LayeredVolumeBlend(meanFreePath));
    }

    return SkyLightingIndirectDiffuseColor(shading, color);
}
