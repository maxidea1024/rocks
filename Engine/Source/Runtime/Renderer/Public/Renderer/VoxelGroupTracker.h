#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <Renderer/VisibleInstances.h>
#include <Renderer/VoxelConeTracing.h>
#include <Renderer/VoxelPageCounts.h>
#include <Renderer/VoxelRowTracker.h>

namespace rocks::render {

class RenderMaterialTable;
class RenderScene;
struct VoxelMeshGroup;

// VoxelConeTracing view 하나가 인스턴스 묶음을 voxel로 만드는 상태다(Docs/Design/Renderer 55.5절
// RSI3a). 프레임마다 장면을 보고 층(정적, 동적)마다 묶음이 점유한 페이지와 다시 만들 페이지를
// 낸다. 낱개 메시는 VoxelRowTracker가, 지형은 TerrainVoxelTracker가 맡는다.
//
// 인스턴스마다 상자를 기억한다. 그래서 자리 순서가 공간과 무관한 묶음도 인스턴스가 닿는 페이지만
// 점유하고, 인스턴스 하나가 움직이면 그 인스턴스의 옛 페이지와 새 페이지만 다시 만든다. 바뀌지
// 않은 묶음은 인스턴스 수와 무관하게 거의 비용이 없다. 창이 움직인 단계만 상자를 모두 다시 센다.
//
// 넣는 행의 규칙(IsVoxelizedFlags)과 머티리얼 값의 간격(VoxelRowMaterialInterval)은 낱개 행과
// 같다. 묶음 전체의 움직임은 가장 세밀한 voxel의 VoxelRowMoveThreshold배를 넘을 때 모든 단계에서
// 다시 만든다. 낱개 행과 달리 단계마다 따로 재지 않는다.
//
// 스레드: 렌더러 lane 전용이다(동기화 없음).
//
// 사용 예(view마다 프레임에 한 번):
//   if (auto updated = tracker.Update(scene, camera, &materials, {}); !updated) {
//       return updated;
//   }
//
//   clipmap.Update(camera, occupants, terrainPages, tracker.Pages(false), tracker.Pages(true));
//   clipmap.MarkPages(VoxelLayer::Static, tracker.Marks(false));
//   clipmap.MarkPages(VoxelLayer::Dynamic, tracker.Marks(true));
//
//   // 다시 만들 페이지마다 그릴 행과 자리다.
//   (void)tracker.AppendPageRows(pageBounds, false, rows, instances);
class ROCKS_RENDERER_API VoxelGroupTracker {
public:
    explicit VoxelGroupTracker(Allocator& allocator) noexcept;
    ~VoxelGroupTracker();

    VoxelGroupTracker(const VoxelGroupTracker&) = delete;
    VoxelGroupTracker& operator=(const VoxelGroupTracker&) = delete;

    // clipmap과 같은 설정으로 페이지 칸을 만들고 기억을 비운다. 다음 Update가 모든 묶음을 새로
    // 들어온 것으로 본다. 오류: 할당 실패(점유와 표시가 빈 채로 남는다).
    Result<void> Configure(const VoxelConeTracingSettings& settings) noexcept;

    // 기억을 비운다. 페이지 칸은 남는다.
    void Clear() noexcept;

    // 장면의 마지막 적용(RenderScene::LastFrame)까지 본다. 부르지 않은 프레임이 사이에 있어도
    // 된다(그동안 바뀐 묶음의 내용을 모두 다시 본다). materials는 재질도 voxel화할 때만 준다:
    // 배정과 머티리얼 값이 바뀐 묶음도 다시 만든다. excluded는 이번에 넣지 않을 장면
    // 행이다(오름차순 — 너무 빨리 움직이는 묶음). 오류: 할당 실패 — 기억을 비운다. 다음 성공한
    // Update가 모든 묶음의 페이지를 다시 만들게 한다.
    Result<void> Update(const RenderScene& scene, const Vec3d& camera,
                        const RenderMaterialTable* materials, Span<const uint32> excluded) noexcept;

    // row를 지난 Update에서 넣었는가다.
    bool IsTracked(uint32 row) const noexcept {
        return row < rows_.Size() && rows_[row].tracked;
    }

    // 넣을 수 있는 행인가(살아 있는 인스턴스 묶음이고 voxel화하는 section이 있다)다.
    static bool IsVoxelizedGroup(const RenderScene& scene, uint32 row) noexcept;

    // 장면 행 row의 재질 voxel을 다시 만들게 표시한다(GPU 행을 늦게 받은 행). Update 뒤, Marks를
    // 읽기 전에 부른다. 넣지 않은 행이면 아무것도 하지 않는다.
    void MarkRowStale(uint32 row) noexcept;

    // movable 층의 창 안 페이지마다 닿는 인스턴스 수다(VoxelClipmap::Update의 staticCounts와
    // movableCounts). 다음 Update까지 유효하다.
    Span<const uint32> Pages(bool movable) const noexcept {
        return layers_[movable ? 1 : 0].Counts();
    }

    // movable 층에서 다시 만들 페이지다(VoxelClipmap::MarkPages). 다음 Update까지 유효하다.
    Span<const uint8> Marks(bool movable) const noexcept {
        return layers_[movable ? 1 : 0].Marks();
    }

    // 상자 page와 겹치는 movable 층의 묶음 행을 rows 뒤에 오름차순으로 붙이고, 겹치는 자리를
    // instances 뒤에 붙인다(DrawRows로 묶어 쓴다). 마지막 Update가 본 장면의 값이다. 오류: 할당
    // 실패(붙이다 만 목록은 쓰지 않는다).
    Result<void> AppendPageRows(const VoxelBounds& page, bool movable, Array<uint32>& rows,
                                VisibleInstances& instances) const noexcept;

private:
    // 장면 행 하나의 기억이다.
    struct Row {
        // 모든 인스턴스를 감싸는 상자다. 인스턴스가 없으면 아무것과도 겹치지 않는다.
        VoxelBounds bounds;
        // 자리의 상자를 만든 primitive 행렬이다. 문턱을 넘기 전의 움직임은 넣지 않는다.
        Mat4d localToWorld;
        // 메시의 local 상자다(자리의 상자를 만든 값).
        RenderLocalBounds local;
        RenderMeshId mesh;
        // MakeVoxelRowKeys의 값이다. materialKey는 마지막으로 반영한 것이다.
        uint64 sectionKey = 0;
        uint64 materialKey = 0;
        // 머티리얼 값 때문에 마지막으로 다시 만들게 한 갱신이다.
        uint64 materialFrame = 0;
        float worldOffsetExtent = 0.0f;
        uint32 generation = 0;
        bool tracked = false;
        bool movable = false;
        // 자리마다의 상자다. 넣은 행이면 늘 있다.
        UniquePtr<VoxelMeshGroup> group;
    };

    // row의 지금 값이다(group은 채우지 않는다).
    static void ReadValues(const RenderScene& scene, uint32 row,
                           const RenderMaterialTable* materials, Row& out) noexcept;
    // 행 전체에 걸리는 값이 같은가다(머티리얼 값은 따로 본다).
    bool IsSamePlacement(const RenderScene& scene, uint32 row, const Row& known,
                         const Row& now) const noexcept;

    Result<void> ReadScene(const RenderScene& scene, const RenderMaterialTable* materials,
                           Span<const uint32> excluded) noexcept;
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
    double minVoxelSize_ = 0.0;
    // 갱신마다 하나씩 오른다. 첫 변경은 기다리지 않게 간격만큼 앞에서 시작한다.
    uint64 updates_ = VoxelRowMaterialInterval;
};

} // namespace rocks::render
