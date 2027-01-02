// 변위 섹션을 compute로 그리는 머티리얼 셰이더 둘(PolyteMaterialRasterCluster.rsf, PolyteMaterialRasterPatch.rsf)이 함께 쓰는
// 준비다(Docs/Design/Polyte 13.4절). 머티리얼 셰이더 파일의 첫 include여야 한다.
//
// 간접 dispatch 하나가 목록의 줄 하나다: MeshDraw.vertexInputRecord가 셰이딩 bin 번호(변위 값의 줄),
// MeshDraw.instanceListOffset이 목록의 줄 번호다. 그룹 수는 감싸 낸다(WrapGroupCount).
#pragma once

#include "/Engine/Private/RayTracing/RayMaterialDerivatives.rsh"

#define RENDER_PATH_DEFERRED 0
#define RENDER_PATH_FORWARD_PLUS 0
#define MESH_PASS_POLYTE_RASTER 1
#include "/Engine/Private/BasePass/MeshPassCommon.rsh"
#include "/Engine/Generated/RendererShaders/PolyteMaterialComputeParameters.rsh"

// Polyte의 공용 함수는 culling과 같은 버퍼를 저마다의 이름으로 읽는다.
#define polyteScene sceneResources_instanceData
#define polyteSkin sceneResources_skinData
#define polyteInstanceCustomData sceneResources_instanceCustomData

#include "/Engine/Private/BasePass/MeshPassPolyteDomain.rsh"
#include "/Engine/Private/BasePass/MeshPassPolyteSection.rsh"
#include "/Engine/Private/Common/ComputeDispatch.rsh"
#include "/Engine/Private/Polyte/PolyteDice.rsh"
#include "/Engine/Private/Polyte/PolytePatchTable.rsh"
#include "/Engine/Private/Polyte/PolyteVisibility.rsh"
#include "/Engine/Shared/PolyteMaterialRasterLayout.h"
#include "/Engine/Shared/PolyteShadingLayout.h"

// word는 표면 번호(PolyteSurfaceCode)다. 가까운 평면보다 앞의 깊이는 가까운 평면으로 누른다(UE FVisBufferPixel).
void WritePolyteRasterPixel(int2 pixel, float depth, uint word) {
    InterlockedMax(polyteVisibility[uint2(pixel)], EncodePolyteSurface(saturate(depth), word));
}

#include "/Engine/Private/Polyte/PolyteDiceTriangle.rsh"

// 대상의 픽셀 크기다.
float2 PolyteRasterSize(PolyteDrawCluster draw) {
    return polyteViews[draw.view * PolyteViewFloat4Count + PolyteViewSizes].xy;
}

bool IsPolyteRasterTwoSided(PolyteDrawCluster draw, uint section) {
    const uint state = MeshPassPolyteSectionState(draw.row, draw.flags, section);
    return ((state & PolyteSectionTwoSided) | (draw.flags & PolyteDrawsTwoSided)) != 0u;
}

// 바탕 삼각형의 weights 자리를 밀어 작은 꼭짓점으로 바꾼다.
float3 PolyteRasterPoint(MeshPassPolyteDomain domain, float3 weights, float4x4 toClip, float2 size) {
    MaterialInputs inputs;
    const VertexInputVaryings vertex = MeshPassPolyteDomainVertex(domain, weights, inputs);
    precise const float4 clip = mul(float4(vertex.translatedWorldPosition, 1.0), toClip);
    return PolyteDicedPoint(clip, size, IsMeshPassPolyteMasked(inputs));
}
