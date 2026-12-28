// 정적 조명 정책이 있는 메시 pass(불투명 base pass, 투명, 물)가 같이 쓰는 정적 조명 입력이다(Docs/Design/Renderer 30.6.4절
// RS7e1·30.6.10절 RS7e4). STATIC_LIGHTING_POLICY가 "없음"이 아닐 때만, 정점 입력(BasePass/MeshPassCommon.rsh) 뒤에
// include한다. 셰이딩 식은 StaticLighting/StaticSurfaceLighting.rsh다.
#pragma once

#include "/Engine/Private/BasePass/MeshPassCommon.rsh"
#include "/Engine/Private/StaticLighting/StaticSurfaceLighting.rsh"

// 이 화소의 표본 입력이다. 위치는 PDO를 옮긴 뒤의 셰이딩 위치다. varyings는 PS가 받은 단계 입력이고 정적 메시의
// 라이트맵 정책만 읽는다(VertexInputVaryings와 같은 타입이다). Polyte의 단계 입력에는 UV가 없어 세 자리의 UV를 읽는다.
StaticLightingSource BasePassStaticLightingSource(MeshPassPixelInput varyings, MaterialInputs inputs) {
#if STATIC_LIGHTING_POLICY == STATIC_LIGHTING_POLICY_LIGHTMAP
    StaticLightingSource source;
#if LIGHTMAP_ANALYTIC_DERIVATIVES
    source.instanceIndex = MeshPassPolyteRow;
    source.uv = MaterialPassCornerLightmapUvs[0];
    source.uvDdx = MaterialPassCornerLightmapUvs[1] - source.uv;
    source.uvDdy = MaterialPassCornerLightmapUvs[2] - source.uv;
#else
    source.instanceIndex = VertexInputGetInstanceIndex(varyings);
    source.uv = VertexInputGetLightmapUv(varyings);
#endif
    return source;
#else
    return VolumeLightmapSource(inputs.translatedWorldPosition, MaterialPassInstance.flags);
#endif
}
