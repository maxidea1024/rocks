// 변위 섹션을 compute로 그리는 머티리얼 셰이더 둘(PolyteMaterialRasterCluster.rsf, PolyteMaterialRasterPatch.rsf)이 함께 쓰는
// 준비다(Docs/Design/Polyte 13.4절). 머티리얼 셰이더 파일의 첫 include여야 한다.
//
// 간접 dispatch 하나가 목록의 줄 하나다: MeshDraw.vertexInputRecord가 셰이딩 bin 번호(변위 값의 줄),
// MeshDraw.instanceListOffset이 목록의 줄 번호다. 그룹 수는 감싸 낸다(WrapGroupCount).
//
// POLYTE_VIRTUAL_SHADOWS가 1이면 visibility buffer 대신 가상 그림자의 풀에 그린다(13.4.3절, UE VIRTUAL_TEXTURE_TARGET). 보이는
// cluster마다 창이 하나이고(shadowPool.y가 창이 시작하는 word다), 변위 값의 줄은 bin이 아니라 칸이다.
//
// 그리기 전에 cluster마다 차례로 부른다:
//   BeginPolyteRaster(draw, visible);                // 모든 스레드
//   CachePolyteRasterPages(WaveGetLaneIndex());      // 모든 스레드. 뒤에 그룹 barrier가 있어야 한다
#pragma once

#ifndef POLYTE_VIRTUAL_SHADOWS
#define POLYTE_VIRTUAL_SHADOWS 0
#endif

#include "/Engine/Private/RayTracing/RayMaterialDerivatives.rsh"

#define RENDER_PATH_DEFERRED 0
#define RENDER_PATH_FORWARD_PLUS 0
#define MESH_PASS_POLYTE_RASTER 1
#if POLYTE_VIRTUAL_SHADOWS
#define MATERIAL_PASS_SHADOW_DEPTH 1
// View 상수는 화면의 것이지만 그림자에는 시간 누적이 없다. 가상 텍스처의 두 level을 섞는다.
#define MATERIAL_PASS_BLENDS_VIRTUAL_TEXTURE_LEVELS 1
#define MATERIAL_PASS_VIEW_VARIES 1
#endif
#include "/Engine/Private/BasePass/MeshPassCommon.rsh"
#if POLYTE_VIRTUAL_SHADOWS
#include "/Engine/Generated/RendererShaders/PolyteShadowMaterialComputeParameters.rsh"
#include "/Engine/Generated/RendererShaders/ShadowDepthConstants.rsh"
#else
#include "/Engine/Generated/RendererShaders/PolyteMaterialComputeParameters.rsh"
#endif

// Polyte의 공용 함수는 culling과 같은 버퍼를 저마다의 이름으로 읽는다.
#define polyteScene sceneResources_instanceData
#define polyteSkin sceneResources_skinData
#define polyteInstanceCustomData sceneResources_instanceCustomData

#if POLYTE_VIRTUAL_SHADOWS
#include "/Engine/Private/Polyte/PolyteVirtualShadow.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowMaterialView.rsh"

// 지금 그리는 창이다(스레드마다).
static VirtualShadowTarget PolyteRasterShadow;

#define MESH_PASS_POLYTE_CLIP_POSITION(translated) VirtualShadowTargetClip(PolyteRasterShadow, translated)
#endif
#include "/Engine/Private/BasePass/MeshPassPolyteDomain.rsh"
#include "/Engine/Private/BasePass/MeshPassPolyteSection.rsh"
#include "/Engine/Private/Common/ComputeDispatch.rsh"
#include "/Engine/Private/Polyte/PolyteDice.rsh"
#include "/Engine/Private/Polyte/PolytePatchTable.rsh"
#include "/Engine/Private/Polyte/PolyteVisibility.rsh"
#include "/Engine/Shared/PolyteMaterialRasterLayout.h"
#include "/Engine/Shared/PolyteShadingLayout.h"

#if POLYTE_VIRTUAL_SHADOWS
static const uint PolyteRasterWindowCells = VirtualShadowSmallWindowPages * VirtualShadowSmallWindowPages;

// 창의 페이지마다의 표 칸이다. 그리지 않을 페이지는 0이다.
groupshared uint PolyteRasterPages[PolyteRasterWindowCells];

// pixel은 창의 화소, word는 풀의 층이다. 먼 면 뒤(0보다 작은 깊이)는 버린다.
void WritePolyteRasterPixel(int2 pixel, float depth, uint word) {
    const uint2 local = uint2(pixel) >> VirtualShadowPageShift;
    const uint entry = PolyteRasterPages[local.y * VirtualShadowSmallWindowPages + local.x];
    if (entry != 0u && depth > 0.0) {
        InterlockedMax(virtualShadowDepths[uint3(VirtualShadowPoolTexel(entry, uint2(pixel)), word)],
                       asuint(min(depth, 1.0)));
    }
}
#else
// word는 표면 번호(PolyteSurfaceCode)다. 가까운 평면보다 앞의 깊이는 가까운 평면으로 누른다(UE FVisBufferPixel).
void WritePolyteRasterPixel(int2 pixel, float depth, uint word) {
    InterlockedMax(polyteVisibility[uint2(pixel)], EncodePolyteSurface(saturate(depth), word));
}
#endif

#include "/Engine/Private/Polyte/PolyteDiceTriangle.rsh"

// 그리는 대상이다(스레드마다).
struct PolyteRasterTarget {
#if !POLYTE_VIRTUAL_SHADOWS
    float4x4 toClip;
#endif
    // clip 좌표가 덮는 픽셀 크기와, 왼쪽 위부터 그릴 수 있는 픽셀 크기다.
    float2 size;
    float2 drawnSize;
};

static PolyteRasterTarget PolyteRaster;

// visible은 보이는 목록의 자리다.
void BeginPolyteRaster(PolyteDrawCluster draw, uint visible) {
#if POLYTE_VIRTUAL_SHADOWS
    PolyteRasterShadow = LoadPolyteShadowTarget(visible, shadowPool.y);
    UseVirtualShadowMaterialView(PolyteRasterShadow.window);
    PolyteRaster.size = float(VirtualShadowSmallWindowPages * VirtualShadowPageTexels).xx;
    PolyteRaster.drawnSize = float2(PolyteRasterShadow.window.pages * VirtualShadowPageTexels);
#else
    PolyteRaster.toClip = LoadPolyteViewClip(draw.view);
    PolyteRaster.size = polyteViews[draw.view * PolyteViewFloat4Count + PolyteViewSizes].xy;
    PolyteRaster.drawnSize = PolyteRaster.size;
#endif
}

// 창의 페이지 표를 스레드들이 나눠 채운다. 화면에서는 하는 일이 없다.
void CachePolyteRasterPages(uint lane) {
#if POLYTE_VIRTUAL_SHADOWS
    if (lane < PolyteRasterWindowCells) {
        PolyteRasterPages[lane] = VirtualShadowDrawnEntry(
            PolyteRasterShadow.window, PolyteRasterShadow.table,
            uint2(lane % VirtualShadowSmallWindowPages, lane / VirtualShadowSmallWindowPages));
    }
#endif
}

// 픽셀과 함께 적는 word다(WritePolyteRasterPixel).
uint PolyteRasterWord(uint visible, uint triangleIndex) {
#if POLYTE_VIRTUAL_SHADOWS
    return PolyteRasterShadow.window.layer;
#else
    return PolyteSurfaceCode(visible, triangleIndex);
#endif
}

bool IsPolyteRasterTwoSided(PolyteDrawCluster draw, uint section) {
    const uint state = MeshPassPolyteSectionState(draw.row, draw.flags, section);
    return ((state & PolyteSectionTwoSided) | (draw.flags & PolyteDrawsTwoSided)) != 0u;
}

// 바탕 삼각형의 weights 자리를 밀어 작은 꼭짓점으로 바꾼다.
float3 PolyteRasterPoint(MeshPassPolyteDomain domain, float3 weights) {
    MaterialInputs inputs;
    const VertexInputVaryings vertex = MeshPassPolyteDomainVertex(domain, weights, inputs);
#if POLYTE_VIRTUAL_SHADOWS
    precise const float4 clip = VirtualShadowTargetClip(PolyteRasterShadow, vertex.translatedWorldPosition);
#else
    precise const float4 clip = mul(float4(vertex.translatedWorldPosition, 1.0), PolyteRaster.toClip);
#endif
    return PolyteDicedPoint(clip, PolyteRaster.size, IsMeshPassPolyteMasked(inputs));
}
