#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/TerrainDrawItem.h>

namespace rocks::render {

// 간추리는 view 하나의 InstanceIndices 항목 범위다(Docs/Design/Renderer 27.4·45.2.12절).
struct InstanceCullRange {
    // indices 안 첫 항목과 항목 수(첫 항목 ~ 마지막 항목)다. 항목이 없으면 둘 다 0이다.
    uint32 begin = 0;
    uint32 count = 0;
    // 묶음과 지형 항목이 실제로 차지한 수다. count와 다르면 사이에 다른 view의 항목이 끼어 있다.
    uint32 covered = 0;

    bool IsContiguous() const noexcept {
        return covered == count;
    }
};

// view가 간추리는 메시 묶음 목록들(depth·머티리얼 depth·velocity·base)과 지형 항목(listEntry가 있는
// 것만)의 범위를 구한다.
//
// 사용 예:
//   const Span<const InstanceBatch> lists[] = {view.batches.View(), view.baseBatches.View()};
//   const InstanceCullRange range = FindInstanceCullRange(lists, view.terrainDraws.View());
ROCKS_RENDERER_API InstanceCullRange FindInstanceCullRange(
    Span<const Span<const InstanceBatch>> lists, Span<const TerrainDrawItem> terrainItems) noexcept;

// 범위 안 항목마다 그 항목이 속한 묶음의 시작(indices 번호)을 starts에 쓴다. 간추리기 CS가 보이는
// 항목을 묶음 시작부터 채우므로 시작이 틀리면 다른 묶음의 자리를 덮어쓴다. 지형은 항목 하나가 묶음
// 하나다. starts는 range.count 칸이고 range는 같은 인자의 FindInstanceCullRange 결과로
// IsContiguous여야 한다.
ROCKS_RENDERER_API void FillInstanceCullStarts(const InstanceCullRange& range,
                                               Span<const Span<const InstanceBatch>> lists,
                                               Span<const TerrainDrawItem> terrainItems,
                                               Span<uint32> starts) noexcept;

// 후보마다 판정할 GPU Scene 행 | 늘 보임 비트를 out에 쓴다. 번호는 AppendInstanceBatches가
// candidates에 적는 후보 번호와 같다(CandidatesOfRow). 판정에서 빼는
// 행(RenderScene::OcclusionExempt)과 아직 GPU 행이 없는 인스턴스는 늘 보인다. out은
// CountCandidates(scene, rows) 칸이다.
//
// 사용 예:
//   Array<uint32> candidates(scratch);
//   (void)candidates.TryResize(CountCandidates(scene, rows));
//   FillInstanceCullCandidates(scene, gpuScene, rows, candidates.View());
ROCKS_RENDERER_API void FillInstanceCullCandidates(const RenderScene& scene,
                                                   const GpuScene& gpuScene, const DrawRows& rows,
                                                   Span<uint32> out) noexcept;

} // namespace rocks::render
