#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderInstanceGroupValues.h>
#include <Renderer/RenderView.h>
#include <Renderer/VisibleInstances.h>

// 인스턴스 묶음의 chunk 판정이다(Docs/Design/Renderer 55.5절). 행 판정(ComputeVisibleRows)을
// 통과한 묶음에서 그릴 chunk를 고른다. 판정은 놓치지 않는 쪽으로만 틀린다: 거리로 뺄 인스턴스의
// 마지막 답은 정점 셰이더가 낸다.
//
// 사용 예(렌더 lane, view마다):
//   (void)render::ComputeVisibleRows(scene, view, scheduler, scratch, visibleRows);
//   (void)render::SelectViewInstances(scene, view, visibleRows.View(), scheduler, scratch,
//                                     visibleInstances);
//   const render::DrawRows rows(visibleRows.View(), &visibleInstances);
namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::render {

struct RenderViewResult;
struct ShadowViewGroup;
struct ShadowViewSetup;
struct VirtualShadowMap;

// ParallelFor batch 하나의 최소 chunk 수다.
inline constexpr usize InstanceVisibilityMinBatchChunks = 1024;

// 묶음에 카메라와의 거리로 달라지는 것이 있는가다: 끝·최소 거리로 인스턴스를 빼거나, 머티리얼이
// 읽는 fade 값이 거리에 달렸다. 이런 묶음은 atlas의 그림자 캐시에 넣지 않는다(가상 그림자는
// 넣는다 — VirtualShadows 4.1절).
ROCKS_RENDERER_API bool DependsOnViewDistance(const RenderInstanceGroupValues& values) noexcept;

// rows(오름차순 장면 행) 가운데 묶음마다 view frustum과 겹치고 그리기 거리 안에 인스턴스가 있을 수
// 있는 chunk를 out에 담는다(앞 내용은 지운다). chunk 상자는 그 행의 WPO 변위 한도만큼 늘린다.
// 거리는 원근 view와 직교 view 모두 카메라에서 잰다. 묶음이 아닌 행은 건너뛴다. scratch는 여러
// 스레드가 해제한다. 오류: 할당 실패(out은 비운다).
ROCKS_RENDERER_API Result<void> SelectViewInstances(const RenderScene& scene,
                                                    const RenderView& view, Span<const uint32> rows,
                                                    WorkerScheduler& scheduler, Allocator& scratch,
                                                    VisibleInstances& out) noexcept;

// 그림자 상수에 담는 카메라 수의 상한이다.
inline constexpr usize MaxShadowCullCameras = 4;

// 그림자 view setup에서 물체의 그리기 거리를 재는 화면이다(53.5절). cascade는 자기 view, VoxelSun은
// 없음(voxel 주입은 view와 무관하다), 나머지는 묶음의 view 전부다. views는 Renderer::Views()다.
ROCKS_RENDERER_API Span<const RenderViewResult>
ShadowDistanceViews(Span<const RenderViewResult> views, const ShadowViewGroup& group,
                    const ShadowViewSetup& setup) noexcept;

// distanceViews 가운데 인스턴스마다의 거리를 재는 화면이다. CPU 판정과 그림자 상수가 같은 답을
// 쓴다. MaxShadowCullCameras보다 많으면 비어 있고, 그때는 거리로 빼지 않는다.
ROCKS_RENDERER_API Span<const RenderViewResult>
ShadowInstanceDistanceViews(Span<const RenderViewResult> distanceViews) noexcept;

// 그림자 view setup에 그림자를 드리우는 chunk를 고른다. 거리는 ShadowInstanceDistanceViews
// (distanceViews) 가운데 하나라도 범위 안이면 남기고, 그것이 비었으면 보지 않는다. 모든 화면에서
// casterThreshold보다 작게 보이는 인스턴스만 있는 chunk도 뺀다(ShadowCasterIsLargeEnough, 0이면
// 빼지 않는다). cachesStatic은 정적 물체의 그림자를 저장해 두는 그림자인가다. 참이면 자주 움직이는
// 묶음만 크기로 뺀다(ShadowCasterSizeThreshold). 나머지는 SelectViewInstances와 같다.
ROCKS_RENDERER_API Result<void>
SelectShadowInstances(const RenderScene& scene, const ShadowViewSetup& setup,
                      Span<const RenderViewResult> distanceViews, double casterThreshold,
                      bool cachesStatic, Span<const uint32> rows, WorkerScheduler& scheduler,
                      Allocator& scratch, VisibleInstances& out) noexcept;

// 광원 하나의 가상 그림자 맵(maps, 최대 32개)에 그림자를 드리우는 chunk를 고른다. chunkMaps는
// out.chunks와 나란한, 그 chunk가 닿는 맵의 bit(순번)다. 크기로는 빼지 않는다. 나머지는
// SelectShadowInstances와 같다.
ROCKS_RENDERER_API Result<void>
SelectVirtualShadowInstances(const RenderScene& scene, Span<const VirtualShadowMap> maps,
                             Span<const RenderViewResult> distanceViews, Span<const uint32> rows,
                             WorkerScheduler& scheduler, Allocator& scratch, VisibleInstances& out,
                             Array<uint32>& chunkMaps) noexcept;

} // namespace rocks::render
