#pragma once

#include <Base/Types.h>
#include <Renderer/DrawItemKey.h>
#include <Renderer/TerrainDrawItem.h>
#include <Renderer/TerrainDrawPhase.h>

namespace rocks::render {

// 장면 기록 하나가 만든 지형 그리기 하나의 진단 값이다(Docs/Design/Renderer 45.2.10절 TNR1b3b2 —
// RendererGpu::LastFrameTerrainDraws, 시험·진단). 그리기 묶음과 같은 값을 그대로 담는다.
//
// 사용 예(Sandbox 지형 장면):
//   for (const TerrainDrawRecord& draw : gpu.LastFrameTerrainDraws()) {
//       if (draw.pass == MeshPass::BasePass && draw.fallbackHeightmap) { ... }
//   }
struct TerrainDrawRecord {
    // 그리기 항목의 pass다(PositionDepth·MaterialDepth·BasePass·ShadowDepth·ShadowMaterial·
    // Wireframe).
    MeshPass pass = MeshPass::BasePass;
    // 그림자 캐시 정적 pass(Refresh)에 그렸는가다. 거짓인 그림자 그리기는 atlas pass다.
    bool shadowCache = false;
    // RenderTerrainTable 행이다.
    uint32 row = 0;
    // 레코드 시작(terrainData float4 번호 — MeshDrawConstants::vertexInputRecord)이다.
    uint32 record = 0;
    // 그린 LOD(TerrainDrawItem::lod)다.
    uint32 lod = 0;
    // LOD 블록 시작(float 번호 — MeshDrawConstants::instanceListOffset)이다.
    uint32 blockStart = 0;
    // 그 LOD의 공유 index 범위다.
    uint32 firstIndex = 0;
    uint32 indexCount = 0;
    // 가림 단계와, 간접 그리기면 InstanceIndices 안 자리(TerrainDrawItem::listEntry)와 그 단계 인자
    // 버퍼(RendererSceneOutput::depthIndirectArgs·baseIndirectArgs) 안 인자 번호다. 인자의 instance
    // 수가 1이면 그렸고 0이면 가려졌다(지형은 instance 목록을 읽지 않아 그림만으로는 알 수 없다).
    TerrainDrawPhase phase = TerrainDrawPhase::Direct;
    uint32 listEntry = NoTerrainListEntry;
    uint32 indirectArg = 0;
    // heightmap이 Ready가 아니어서 검정 fallback을 묶었는가다.
    bool fallbackHeightmap = false;
};

} // namespace rocks::render
