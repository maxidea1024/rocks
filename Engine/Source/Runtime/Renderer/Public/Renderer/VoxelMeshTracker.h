#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <Renderer/DrawItemKey.h>
#include <Renderer/VisibleInstances.h>
#include <Renderer/VoxelConeTracing.h>
#include <Renderer/VoxelPageCounts.h>

namespace rocks::render {

class RenderScene;
struct VoxelMeshGroup;

// VoxelConeTracing view 하나가 메시를 voxel로 만드는 상태다(Docs/Design/Renderer 36.5절 VC2b,
// 55.5절 RSI3a). 프레임마다 장면을 보고 층(정적, 동적)마다 메시가 점유한 페이지와 다시 만들
// 페이지를 낸다. 지형은 TerrainVoxelTracker가 맡는다.
//
// 인스턴스 묶음은 인스턴스마다 상자를 기억한다. 그래서 자리 순서가 공간과 무관한 묶음도 인스턴스가
// 닿는 페이지만 점유하고, 인스턴스 하나가 움직이면 그 인스턴스의 옛 페이지와 새 페이지만 다시
// 만든다. 바뀌지 않은 묶음은 인스턴스 수와 무관하게 거의 비용이 없다. 창이 움직인 단계만 상자를
// 모두 다시 센다.
//
// 넣는 행은 살아 있고 보이며 불투명·마스크 section이 있는 행이다. 입자와, 거리장이나 동적 간접
// 조명에서 뺀 행(RenderInstanceNoDistanceField, RenderInstanceNoDynamicIndirect)은 넣지 않는다.
//
// 스레드: 렌더러 lane 전용이다(동기화 없음).
//
// 사용 예(view마다 프레임에 한 번):
//   if (auto updated = tracker.Update(scene, camera); !updated) {
//       return updated;
//   }
//
//   clipmap.Update(camera, {}, {}, tracker.Pages(false));
//   clipmap.MarkPages(tracker.Marks(false));
//
//   // 다시 만들 페이지마다 그릴 행과 자리다.
//   (void)tracker.AppendPageRows(pageBounds, false, rows, instances);
class ROCKS_RENDERER_API VoxelMeshTracker {
public:
    explicit VoxelMeshTracker(Allocator& allocator) noexcept;
    ~VoxelMeshTracker();

    VoxelMeshTracker(const VoxelMeshTracker&) = delete;
    VoxelMeshTracker& operator=(const VoxelMeshTracker&) = delete;

    // clipmap과 같은 설정으로 페이지 칸을 만들고 기억을 비운다. 다음 Update가 모든 메시를 새로
    // 들어온 것으로 본다. 오류: 할당 실패(점유와 표시가 빈 채로 남는다).
    Result<void> Configure(const VoxelConeTracingSettings& settings) noexcept;

    // 기억을 비운다. 페이지 칸은 남는다.
    void Clear() noexcept;

    // 장면의 마지막 적용(RenderScene::LastFrame)까지 본다. 부르지 않은 프레임이 사이에 있어도
    // 된다(그동안 바뀐 묶음의 내용을 모두 다시 본다). 오류: 할당 실패 — 기억을 비운다. 다음 성공한
    // Update가 모든 메시의 페이지를 다시 만들게 한다.
    Result<void> Update(const RenderScene& scene, const Vec3d& camera) noexcept;

    // 장면 행 row의 재질 voxel을 다시 만들게 표시한다(GPU 행을 늦게 받은 행). Update 뒤, Marks를
    // 읽기 전에 부른다. 넣지 않은 행이면 아무것도 하지 않는다.
    void MarkRowStale(uint32 row) noexcept;

    // movable 층의 창 안 페이지마다 닿는 메시 수다(VoxelClipmap::Update의 windowCounts). 다음
    // Update까지 유효하다.
    Span<const uint32> Pages(bool movable) const noexcept {
        return layers_[movable ? 1 : 0].Counts();
    }

    // movable 층에서 다시 만들 페이지다(VoxelClipmap::MarkPages). 다음 Update까지 유효하다.
    Span<const uint8> Marks(bool movable) const noexcept {
        return layers_[movable ? 1 : 0].Marks();
    }

    // 상자 page와 겹치는 movable 층의 행을 rows 뒤에 붙이고, 그 가운데 묶음 행의 겹치는 자리를
    // instances 뒤에 붙인다(DrawRows로 묶어 쓴다). 마지막 Update가 본 장면의 값이다. 오류: 할당
    // 실패(붙이다 만 목록은 쓰지 않는다).
    Result<void> AppendPageRows(const VoxelBounds& page, bool movable, Array<uint32>& rows,
                                VisibleInstances& instances) const noexcept;

    // voxel로 만드는 그리기 항목(depth pass의 불투명·마스크 section)인가다.
    static bool IsVoxelizedItem(const DrawItemKey& item) noexcept;

private:
    // 장면 행 하나의 기억이다.
    struct Row {
        // 낱개 행의 상자나 묶음의 모든 인스턴스를 감싸는 상자다. 인스턴스가 없으면 아무것과도
        // 겹치지 않는다.
        VoxelBounds bounds;
        Mat4d localToWorld;
        // 메시의 local 상자다(묶음 — 자리의 상자를 만든 값).
        RenderLocalBounds local;
        RenderMeshId mesh;
        // voxel로 만드는 section 번호의 해시와 배정된 머티리얼의 해시다.
        uint64 sectionKey = 0;
        uint64 materialKey = 0;
        float worldOffsetExtent = 0.0f;
        uint32 generation = 0;
        bool tracked = false;
        bool movable = false;
        // 묶음의 자리다. 낱개 행이면 비었다.
        UniquePtr<VoxelMeshGroup> group;
    };

    // row의 지금 값이다(group은 채우지 않는다).
    static void ReadValues(const RenderScene& scene, uint32 row, Row& out) noexcept;
    // 행 전체에 걸리는 값이 같은가다(머티리얼은 따로 본다).
    static bool IsSamePlacement(const RenderScene& scene, uint32 row, const Row& left,
                                const Row& right) noexcept;

    Result<void> ReadScene(const RenderScene& scene) noexcept;
    Result<void> AddRow(const RenderScene& scene, uint32 row, Row& now) noexcept;
    void RemoveRow(Row& entry) noexcept;
    Result<void> UpdateGroup(const RenderScene& scene, uint32 row, Row& entry) noexcept;
    void RefillLayer(bool movable) noexcept;

    VoxelPageCounts& LayerOf(const Row& entry) noexcept {
        return layers_[entry.movable ? 1 : 0];
    }

    Allocator* allocator_;
    // 장면 행 순이다.
    Array<Row> rows_;
    // 정적 층과 동적 층이다.
    VoxelPageCounts layers_[2];
    // chunk마다 이번 갱신이 건드린 자리의 bit다(UpdateGroup).
    Array<uint64> slotScratch_;
    // 마지막으로 본 장면 적용의 프레임(RenderScene::LastFrame)과 순번(ApplyCount)이다.
    uint64 seenFrame_ = 0;
    uint64 seenApply_ = 0;
};

} // namespace rocks::render
