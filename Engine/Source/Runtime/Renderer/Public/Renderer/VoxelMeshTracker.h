#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <Renderer/DrawItemKey.h>
#include <Renderer/VisibleInstances.h>
#include <Renderer/VoxelConeTracing.h>
#include <Renderer/VoxelMeshChange.h>

namespace rocks::render {

class RenderInstanceGroup;
class RenderScene;

// VoxelConeTracing view 하나가 메시를 voxel로 만드는 상태다(Docs/Design/Renderer 36.5절 VC2b,
// 55.5절 RSI3a). 프레임마다 장면을 보고 층(정적, 동적)마다 메시가 점유한 상자와 다시 만들 영역을
// 낸다. 지형은 TerrainVoxelTracker가 맡는다.
//
// 단위는 조각이다. 낱개 행은 조각이 하나이고, 인스턴스 묶음은 자리 64개짜리 chunk가 조각 하나다.
// 그래서 넓게 흩어진 묶음도 인스턴스가 있는 곳만 점유하고, 인스턴스 하나가 움직이면 그 chunk만 다시
// 만든다.
//
// 넣는 행은 살아 있고 보이며 불투명·마스크 section이 있는 행이다. 입자와, 거리장이나 동적 간접
// 조명에서 뺀 행(RenderInstanceNoDistanceField, RenderInstanceNoDynamicIndirect)은 넣지 않는다.
//
// 스레드: 렌더러 lane 전용이다(동기화 없음).
//
// 사용 예(view마다 프레임에 한 번):
//   if (auto updated = tracker.Update(scene); !updated) {
//       return updated;
//   }
//
//   clipmap.Update(camera, tracker.Occupied(false));
//   for (const VoxelMeshChange& change : tracker.Changes()) {
//       ...MarkDirty 또는 MarkStale
//   }
//
//   // 다시 만들 페이지마다 그릴 행과 chunk다.
//   (void)tracker.AppendPageRows(pageBounds, false, rows, instances);
class ROCKS_RENDERER_API VoxelMeshTracker {
public:
    explicit VoxelMeshTracker(Allocator& allocator) noexcept;

    // 기억을 비운다(clipmap을 다시 설정할 때 — 다음 Update가 모든 조각을 새로 들어온 것으로 본다).
    void Clear() noexcept;

    // 장면의 마지막 적용(RenderScene::LastFrame)까지 본다. 부르지 않은 프레임이 사이에 있어도
    // 된다(묶음의 내용을 모두 다시 본다). 오류: 할당 실패 — 결과는 비고 기억은 그대로다(다음
    // Update가 이번 것까지 함께 낸다).
    Result<void> Update(const RenderScene& scene) noexcept;

    // movable 층에서 메시가 점유한 상자다(VoxelClipmap::Update의 occupied). 다음 Update까지
    // 유효하다.
    Span<const VoxelBounds> Occupied(bool movable) const noexcept {
        return movable ? movingOccupied_.View() : occupied_.View();
    }

    // 마지막 Update에서 바뀐 영역이다(행 순 — 옛 상자, 새 상자). 다음 Update까지 유효하다.
    Span<const VoxelMeshChange> Changes() const noexcept {
        return changes_.View();
    }

    // 상자 page와 겹치는 movable 층의 행을 rows 뒤에 붙이고, 그 가운데 묶음 행의 겹치는 chunk를
    // instances 뒤에 붙인다(DrawRows로 묶어 쓴다). 마지막 Update가 본 장면의 값이다. 오류: 할당
    // 실패(붙이다 만 목록은 쓰지 않는다).
    Result<void> AppendPageRows(const VoxelBounds& page, bool movable, Array<uint32>& rows,
                                VisibleInstances& instances) const noexcept;

    // voxel로 만드는 그리기 항목(depth pass의 불투명·마스크 section)인가다.
    static bool IsVoxelizedItem(const DrawItemKey& item) noexcept;

private:
    // 조각 하나의 기억이다.
    struct Piece {
        VoxelBounds bounds;
        // chunk의 점유 bit다. 낱개 행은 1이다. 0이면 나머지 값은 뜻이 없다.
        uint64 occupied = 0;
        // local 행렬의 해시와, random·custom data의 해시다(낱개 행은 0).
        uint64 shape = 0;
        uint64 values = 0;
    };

    // 장면 행 하나의 기억이다.
    struct Row {
        // 조각 상자의 합이다. 조각이 없으면 아무것과도 겹치지 않는다.
        VoxelBounds bounds;
        Mat4d localToWorld;
        RenderMeshId mesh;
        // voxel로 만드는 section 번호의 해시와 배정된 머티리얼의 해시다.
        uint64 sectionKey = 0;
        uint64 materialKey = 0;
        usize firstPiece = 0;
        uint32 pieceCount = 0;
        uint32 generation = 0;
        bool tracked = false;
        bool movable = false;
        bool isGroup = false;
    };

    Result<void> ReadScene(const RenderScene& scene) noexcept;
    // 행의 지금 값을 nextPieces_와 out에 담는다. before는 같은 행의 기억이다.
    Result<void> ReadRow(const RenderScene& scene, uint32 row, const Row& before,
                         Row& out) noexcept;
    Result<void> ReadGroup(const RenderScene& scene, uint32 row, const RenderInstanceGroup& group,
                           const Row& before, Row& out) noexcept;
    // 기억과 지금 값의 차이를 changes_에 넣는다.
    Result<void> Compare(const Row& before, const Row& after) noexcept;
    Result<void> PushOccupied(const Row& row) noexcept;
    void ClearResults() noexcept;

    Array<Row> rows_;
    Array<Piece> pieces_;
    Array<Row> nextRows_;
    Array<Piece> nextPieces_;
    Array<VoxelBounds> occupied_;
    Array<VoxelBounds> movingOccupied_;
    Array<VoxelMeshChange> changes_;
    // chunk마다 이번 갱신이 건드렸는가다(ReadGroup).
    Array<uint8> chunkScratch_;
    // 마지막으로 본 장면 적용의 프레임(RenderScene::LastFrame)과 순번(ApplyCount)이다.
    uint64 seenFrame_ = 0;
    uint64 seenApply_ = 0;
};

} // namespace rocks::render
