#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/TerrainVoxelChange.h>
#include <Renderer/TerrainVoxelRow.h>
#include <Renderer/VoxelConeTracing.h>

namespace rocks::render {

class RenderMaterialTable;
class RenderTerrainTable;

// VoxelConeTracing view 하나가 지형을 voxel로 만드는 상태다(Docs/Design/Renderer 45.2.12절
// TNR1d3b). 프레임마다 지형 테이블을 보고 단계마다 지형 표면이 지나는 페이지와 다시 만들 영역을
// 낸다. 지형은 늘 정적 층이다.
//
// 행 하나는 단계마다 따로 들어간다: 살아 있고 보이며(visibleInMainPass) LOD 칸이 있고
// readyRows가 참이고, 그 단계 LOD의 머티리얼이 불투명·마스크 표면인 단계다. 투명·물·Volume과
// 머티리얼을 기다리는 단계는 빠진다.
//
// 스레드: 렌더러 lane 전용이다(ChooseMaterial이 로그 기억을 바꾼다).
//
// 사용 예(view마다 프레임에 한 번):
//   if (auto updated = tracker.Update(scene.Terrains(), renderer.Materials(), settings,
//                                     renderer.TerrainVoxelLods(), readyRows, camera);
//       !updated) {
//       return updated;
//   }
//
//   clipmap.Update(camera, meshBounds, tracker.Pages());
//   for (const TerrainVoxelChange& change : tracker.Changes()) {
//       clipmap.MarkDirty(change.dirtyLevels, change.bounds.min, change.bounds.max);
//       clipmap.MarkStale(change.staleLevels, change.bounds.min, change.bounds.max);
//   }
class ROCKS_RENDERER_API TerrainVoxelTracker {
public:
    explicit TerrainVoxelTracker(Allocator& allocator) noexcept;

    // 기억을 비운다(clipmap을 다시 설정할 때 — 다음 Update가 모든 행을 새로 들어온 것으로 본다).
    void Clear() noexcept;

    // 이번 프레임 값을 만든다. lodBlocks는 FillTerrainVoxelLods 결과(단계 × 칸)이고 크기가 맞지
    // 않으면(voxel 블록 상한 초과 등) 지형이 없는 것으로 본다. readyRows는 행마다 그릴 자료가
    // 준비됐는가(레코드가 있고 heightmap이 Ready)이고 짧으면 나머지는 거짓이다. settings의 배치가
    // 바뀌면 먼저 Clear를 부른다. 오류: 할당 실패(기억은 비었다 — 다음 프레임에 다시 시작한다).
    Result<void> Update(const RenderTerrainTable& table, const RenderMaterialTable& materials,
                        const VoxelConeTracingSettings& settings, Span<const float> lodBlocks,
                        Span<const uint8> readyRows, const Vec3d& camera) noexcept;

    // 단계마다 지형이 점유한 창 안 페이지다(VoxelClipmap::Update의 windowPages).
    Span<const uint8> Pages() const noexcept {
        return pages_.View();
    }

    // 마지막 Update에서 바뀐 영역이다(행 순 — 옛 상자, 새 상자).
    Span<const TerrainVoxelChange> Changes() const noexcept {
        return changes_.View();
    }

    // 행마다 voxel 대상 값이다(테이블 행 수).
    Span<const TerrainVoxelRow> Rows() const noexcept {
        return rows_.View();
    }

private:
    Result<void> UpdateRows(const RenderTerrainTable& table, const RenderMaterialTable& materials,
                            const VoxelConeTracingSettings& settings, Span<const float> lodBlocks,
                            Span<const uint8> readyRows, uint32& occupancyLevels) noexcept;
    // 단계 하나의 점유 페이지를 다시 만든다.
    Result<void> RebuildPages(const RenderTerrainTable& table,
                              const VoxelConeTracingSettings& settings, uint32 level) noexcept;

    Array<TerrainVoxelRow> rows_;
    Array<TerrainVoxelChange> changes_;
    Array<uint8> pages_;
    Array<VoxelBounds> boundsScratch_;
    IntVec3 windows_[VoxelMaxLevels];
    // pages_가 맞는 단계의 비트다.
    uint32 validLevels_ = 0;
};

} // namespace rocks::render
