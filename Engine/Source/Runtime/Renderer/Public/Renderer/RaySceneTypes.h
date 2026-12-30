#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>
#include <Renderer/RayOpacityCache.h>

namespace rocks::render {

// 장면의 인스턴스 하나를 광선 추적에 넣는 방식이다(Docs/Design/RayScene 1.4절).
struct RayInstanceTraits {
    // RayMask*의 조합이다. 0이면 장면에 넣지 않는다.
    uint32 mask = 0;
    // 양면 머티리얼이 있어 면 가리기를 끈다.
    bool twoSided = false;
    // 셰이더가 후보마다 구획을 본다.
    bool forceNonOpaque = false;
    // 앞면이 시계 방향이다(RayDeformShape::mirrored).
    bool mirrored = false;
};

// 주 view 하나의 지형 LOD다. lods는 RenderViewResult::terrainLods이고 block은 TerrainFrame의 LOD
// 블록 번호다.
struct RayTerrainViewLods {
    ViewId view;
    uint32 block = 0;
    Span<const float> lods;
};

// 광선 추적 장면을 만드는 view 하나다.
struct RaySceneViewDesc {
    ViewId view;
    Vec3d origin;
    // 이 view의 지형 LOD 블록(RenderViewResult::terrainLods)과 그 번호(TerrainFrame의 블록)다.
    // 비었으면 이 view에 지형이 없다.
    Span<const float> terrainLods;
    uint32 terrainLodBlock = 0;
    // 경로 추적 view다. 거리와 크기로 인스턴스를 빼지 않고(10.2절 — 그리기 거리는 지킨다), 반투명
    // 구획의 히트의 묶음과 투과 테이블을 요청한다(10.13절).
    bool pathTraced = false;
    // 런타임 가상 텍스처에만 그리는 물체를 보이는 view다(Docs/Design/VirtualTexture 8.2절).
    bool showVirtualTexturePrimitives = false;
};

// 마스크나 반투명 구획의 기록 번호와, 그 구획이 받은 테이블이다(테이블을 쓰지 않으면 빈 값).
struct RayMaskedRecord {
    uint32 record = 0;
    RayOpacityRef opacity;
};

// view의 TLAS에 넣을 인스턴스 하나다. BLAS가 아직 없을 수 있다(GPU 쪽이 거른다).
struct RayInstanceCandidate {
    // RayGeometryCache의 칸이다.
    uint32 geometry = 0;
    // RayInstance의 idAndMask와 hitGroupOffsetAndFlags다.
    uint32 idAndMask = 0;
    uint32 hitGroupOffsetAndFlags = 0;
};

} // namespace rocks::render
