// slab closure를 직접광·간접광 함수의 셰이딩 값으로 바꾼다(Docs/Design/LayeredSurface 8.7·10.2절). closure 조명
// pass(LayeredClosureLighting.rsf)와 forward 조명(LayeredForwardLighting.rsh)이 같은 값을 쓴다. LAYERED_SLAB_SHADING이
// 1인 셰이더만 넣는다.
//
// 사용 예:
//   lit.shading = LayeredSlabShadingParameters(slab, normal, tangent);
//   color += slab.weight * LightingSplitSum(EvaluateDirectLighting(lit));
#pragma once

#include "/Engine/Private/Common/ViewMode.rsh"
#include "/Engine/Private/Layered/LayeredClosureSurface.rsh"
#include "/Engine/Private/Shading/ClearCoatBottomNormal.rsh"

// normal은 closure의 단위 법선, tangent는 접선(이방성이 없으면 쓰지 않는다)이다. 보기 모드 재정의를 적용한다.
ShadingParameters LayeredSlabShadingParameters(LayeredSlab slab, float3 normal, float3 tangent) {
    SurfaceAttributes surface = LayeredClosureModel(slab);
    LayeredMetallicFromSlab(slab.diffuseAlbedo, slab.f0, surface);
#if CLEAR_COAT_BOTTOM_NORMAL
    surface.clearCoatBottomNormal = DecodeClearCoatBottomNormal(slab.clearCoatBottomNormal, normal);
#endif
    ShadingParameters shading = MakeShadingParameters(surface);
    shading.diffuseColor = slab.diffuseAlbedo;
    shading.f0 = slab.f0;
    ApplyViewModeShadingOverride(shading);
    shading.slab = slab;
    shading.slab.f0 = shading.f0;
    shading.tangent = tangent;
    return shading;
}
