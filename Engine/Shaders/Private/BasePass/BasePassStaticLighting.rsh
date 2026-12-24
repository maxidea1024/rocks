// 불투명 base pass(GBufferPass.rsf, ForwardOpaquePass.rsf)가 같이 쓰는 정적 조명 입력이다(Docs/Design/Renderer 30.6.4절
// RS7e1·30.6.10절 RS7e4). STATIC_LIGHTING_POLICY가 "없음"이 아닐 때만, 정점 입력(BasePass/MeshPassCommon.rsh) 뒤에
// include한다. 셰이딩 식은 StaticLighting/StaticSurfaceLighting.rsh다.
#pragma once

#include "/Engine/Private/BasePass/MeshPassCommon.rsh"
#include "/Engine/Private/StaticLighting/StaticSurfaceLighting.rsh"

// 이 화소의 표본 입력이다. 위치는 PDO를 옮긴 뒤의 셰이딩 위치다.
StaticLightingSource BasePassStaticLightingSource(VertexInputVaryings varyings, MaterialInputs inputs) {
#if STATIC_LIGHTING_POLICY == STATIC_LIGHTING_POLICY_LIGHTMAP
    StaticLightingSource source;
    source.instanceIndex = VertexInputGetInstanceIndex(varyings);
    source.uv = VertexInputGetLightmapUv(varyings);
    return source;
#else
    return VolumeLightmapSource(inputs.translatedWorldPosition, MaterialPassInstance.flags);
#endif
}
