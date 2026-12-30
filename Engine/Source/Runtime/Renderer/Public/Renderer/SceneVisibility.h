#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/DrawDistance.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderView.h>

// 가시성 V1이다(Docs/Design/Renderer 22.6절, 5.3절). world bounds 상자를 view frustum과 그리기 거리
// (53.5절)로 판정한다(UE 기본처럼 상자만 — 구 판정 먼저 하지 않음). 판정은 카메라 상대 double이고
// 경계는 보인다로 친다(가시 물체 누락 0). 행을 ParallelFor로 나누고 결과는 행 번호 오름차순이다.
//
// 사용 예(렌더 lane):
//   if (auto done = render::ComputeVisibleRows(scene, view, scheduler, scratch, visible); !done) {
//   ... }
namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::render {

// ParallelFor batch 하나의 최소 행 수다(행 하나의 판정이 가벼워 분배 비용을 나눈다).
inline constexpr usize VisibilityMinBatchRows = 1024;

// 인스턴스 하나의 V1 판정이다(Visible 플래그, 그리기 거리 범위, frustum 상자 겹침). 직렬 참조와
// ComputeVisibleRows가 같은 식을 쓴다.
ROCKS_RENDERER_API bool IsInstanceVisible(const BoxSphereBounds<double>& worldBounds, uint32 flags,
                                          const DrawDistanceRange& drawDistance,
                                          const RenderView& view) noexcept;

// scene의 살아 있는 행 가운데 보이는 행을 visibleRows에 오름차순으로 채운다(앞 내용은 지운다).
// hiddenFlags의 RenderInstanceFlag 하나라도 켠 행은 보이지 않는다(capture view가 반사·하늘 capture
// 표시를 준다 — 53.2절). scratch는 ParallelFor helper 본문과 행 마커 배열을 할당한다(여러 스레드
// 해제 지원). 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> ComputeVisibleRows(const RenderScene& scene, const RenderView& view,
                                                   WorkerScheduler& scheduler, Allocator& scratch,
                                                   Array<uint32>& visibleRows,
                                                   uint32 hiddenFlags = 0) noexcept;

// 지형 테이블의 보이는 행을 visibleRows에 오름차순으로 채운다(Docs/Design/Renderer 45.2.9절 TNR1b3
// — 앞 내용은 지운다). 살아 있고 GPU 행과 LOD 칸이 있는 행 가운데 IsInstanceVisible(world bounds,
// visibleInMainPass면 RenderInstanceVisible, maxDrawDistance, view)인 행이다. HZB occlusion은
// TNR1d다. 가상 텍스처에만 그리는 component는 그것을 보이는 view가 아니면 뺀다(virtualTextureRows는
// 그 테이블의 것 — Docs/Design/VirtualTexture 8.2절). 행 수가 VisibilityMinBatchRows를 넘으면
// ComputeVisibleRows처럼 ParallelFor로 나눈다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void>
ComputeVisibleTerrain(const RenderTerrainTable& table,
                      const VirtualTexturePrimitives& virtualTextureRows, const RenderView& view,
                      WorkerScheduler& scheduler, Allocator& scratch,
                      Array<uint32>& visibleRows) noexcept;

} // namespace rocks::render
