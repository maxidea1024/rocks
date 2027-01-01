#pragma once

#include <Core/Containers/Span.h>
#include <Meta/LaneTransfer.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/RenderIdleMovableReport.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderParticles.h>
#include <RenderData/RenderPolyteReport.h>
#include <RenderData/RenderSimpleElements.h>
#include <RenderData/RenderSurfaceMaterialTrace.h>
#include <RenderData/RenderTargetDraw.h>
#include <RenderData/RenderTerrainGrassMap.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>

// 렌더러 프레임 packet이다(Docs/Design/Renderer 22.2절). 게임 lane이 프레임 arena에 목록을 두고
// RenderLane::SubmitFrame으로 넘긴다. 장면 하나에 view 여럿(5.1절 ViewSet)이다.
namespace rocks::render {

struct RendererFramePacket {
    RenderSceneId scene;
    SceneChangeList changes;
    Span<const ViewDesc> views;
    // 프레임 단순 요소 집합이다(39장 RS13 — 장면 상태가 아니다, 이 프레임에만 그린다).
    Span<const RenderSimpleElementSet> simpleElements;
    // 이 프레임의 입자 값과 묶음이다(53.13절 FU13 — 장면의 Particles 행을 그린다, 이 프레임에만
    // 그린다).
    RenderParticleFrame particles;
    // 편집 picking 요청이다(49.4절 SP-RN2a — 이 프레임의 에디터 view 카메라로 판정, 결과는 readback
    // 통지). 비면 hit proxy pass가 없다.
    Span<const EditorPickRequest> editorPicks;
    // 렌더러가 이 장면의 답을 적는 자리다(Docs/Design/Polyte 8.1.1절). null이면 적지 않는다.
    RenderPolyteReport* polyteReport = nullptr;
    // 렌더러가 움직이지 않는 Movable을 센 결과를 적는 자리다(43.5h절). null이면 적지 않는다.
    RenderIdleMovableReport* idleMovableReport = nullptr;
    // grass map을 그릴 지형 component다(55.7절 TNR10 — 결과는 요청마다 readback 통지 하나). view가
    // 없는 packet도 싣는다.
    Span<const RenderTerrainGrassMapRequest> terrainGrassMaps;
    // 표면의 물리 재질을 물을 광선이다(Docs/Design/MaterialSystem 21.6절 — 결과는 요청마다 readback
    // 통지 하나). 이 packet의 장면 변경을 적용한 뒤에 그린다. view가 없는 packet도 싣는다.
    Span<const RenderSurfaceMaterialTraceRequest> surfaceMaterialTraces;
    // render target에 그릴 머티리얼과 지울 render target이다(Docs/Design/RenderTargetTexture 7.4절
    // — 결과는 요청마다 readback 통지 하나). view와 grass map보다 먼저 그린다. view가 없는 packet도
    // 싣는다.
    RenderTargetDrawList targetDraws;
};

} // namespace rocks::render

ROCKS_LANE_TRANSFERABLE(rocks::render::RendererFramePacket);
