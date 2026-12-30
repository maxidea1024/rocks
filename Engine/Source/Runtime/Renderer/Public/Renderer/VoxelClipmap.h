#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/VoxelConeTracing.h>

// VoxelConeTracing clipmap의 페이지 상태와 갱신 순서다(Docs/Design/Renderer 36.2절 VC1·36.6c절
// BW5c·36.7.3절 VC8c). 단계마다 카메라 중심 창(P³ 페이지)을 옮기고, 정적·동적 두 층의 페이지가
// brick pool 하나를 나눠 쓴다. 페이지는 "아직 만들지 않음 → 만듦(brick 있음 또는 비어 있음) →
// dirty"를 돈다.
//
// 사용 예(프레임마다):
//   render::VoxelClipmap clipmap(allocator);
//   clipmap.Configure(settings);                          // 처음과 배치가 바뀔 때
//   clipmap.Update(cameraLocation, occupants, terrainPages); // 창 이동·점유·페이지마다 행 목록
//   clipmap.MarkDirty(layer, level, changedMin, changedMax);
//   clipmap.TakeUpdates(budget, &MeasurePage, &context, updates);
//   for (const render::VoxelPageUpdate& update : updates) {
//       clipmap.EachRow(update, [&](uint32 row) noexcept { ... });
//   }
// 스레드: 렌더 lane 한 곳에서만 쓴다.
namespace rocks::render {

// voxel화할 행 하나의 world 상자다. 같은 호출 안에서 row 오름차순으로 준다.
struct VoxelOccupant {
    VoxelBounds bounds;
    uint32 row = 0;
    VoxelLayer layer = VoxelLayer::Static;
};

// 한 프레임 갱신 상한이다.
struct VoxelUpdateBudget {
    // voxel화할 페이지 수다.
    uint32 pages = 0;
    // 겹치는 삼각형을 세어 볼 페이지 수다(비어 있는 페이지는 pages를 쓰지 않으므로 따로 막는다).
    uint32 probes = 256;
    // 측정 비용(VoxelPageMeasure)의 합이다. 페이지 하나는 이보다 커도 뽑는다.
    uint64 cost = 1u << 20;
};

// 페이지를 만드는 비용이다. 0이면 겹치는 표면이 없다(brick을 주지 않는다). page.brick은 정해지기
// 전이라 읽지 않는다.
using VoxelPageMeasure = uint64 (*)(void* user, const VoxelPageUpdate& page) noexcept;

class ROCKS_RENDERER_API VoxelClipmap {
public:
    explicit VoxelClipmap(Allocator& allocator) noexcept;

    // 설정으로 페이지 표와 brick free list를 만든다(모든 페이지를 비운다 — 다음 Update가 다시
    // 채운다). 오류: 설정이 쓸 수 없으면 InvalidArgument, 할당 실패.
    Result<void> Configure(const VoxelConeTracingSettings& settings) noexcept;

    // 단계마다 창을 카메라 페이지 중심으로 옮기고, 창을 떠나거나 점유가 풀린 페이지의 brick을
    // 돌려받고, 새로 점유된 페이지를 "아직 만들지 않음"으로 둔다. 페이지마다 겹친 행 목록도 다시
    // 만든다. 오류: 할당 실패(행 목록이 일부 빠진다 — 그 프레임 voxel화를 멈춘다).
    //
    // windowPages는 상자로 나타낼 수 없는 정적 층 점유다(지형 — 45.2.12절 TNR1d3b): 단계마다 창 안
    // 페이지 하나에 한 byte(0이 아니면 점유)이고 자리는 단계 × P³ + (z × P + y) × P + x다. x·y·z는
    // VoxelWindowOriginAt(settings, 단계, camera)에서 센다. 크기가 단계 × P³이 아니면 비운 것으로
    // 본다.
    //
    // staticCounts와 movableCounts는 층마다의 인스턴스 묶음 점유다(55.5절 RSI3a —
    // VoxelGroupTracker::Pages). 칸은 windowPages와 같고 0이 아니면 점유다.
    Result<void> Update(const Vec3d& camera, Span<const VoxelOccupant> occupants,
                        Span<const uint8> windowPages = {}, Span<const uint32> staticCounts = {},
                        Span<const uint32> movableCounts = {}) noexcept;

    // 상자와 겹친 단계 level 창 안 점유 페이지를 dirty로 둔다(행 추가·삭제·이동 — 옛·새 상자 둘
    // 다). 이미 dirty인 페이지가 기다린 시간은 그대로다.
    void MarkDirty(VoxelLayer layer, uint32 level, const Vec3d& min, const Vec3d& max) noexcept;
    // 창 안 페이지마다의 표시(VoxelPageCounts::Marks — 칸은 Update의 windowPages와 같다)가 0이 아닌
    // 점유 페이지를 dirty로 둔다. 같은 카메라의 Update 뒤에 부른다. 크기가 다르면 아무것도 하지
    // 않는다.
    void MarkPages(VoxelLayer layer, Span<const uint8> marks) noexcept;
    // 페이지 하나를 dirty로 둔다(그 프레임에 메시가 준비되지 않아 다시 만들 페이지 — 창 밖·비점유면
    // 아무것도 하지 않는다).
    void MarkPageDirty(const VoxelPageUpdate& page) noexcept;
    // 상자가 모든 단계의 창에서 걸치는 페이지 수다(마지막 Update의 창).
    uint32 PageCount(const VoxelBounds& bounds) const noexcept;

    // 만들 페이지를 고른다. 아직 만들지 않은 페이지가 예산의 절반까지 먼저(먼 단계부터, 같은 단계는
    // 카메라와 가까운 순), 다음은 만든 dirty 페이지가 기다린 시간 × 2^(단계 수 − 단계) ÷ (1 +
    // 거리)가 큰 순, 남은 예산은 다시 아직 만들지 않은 페이지다. 겹치는 표면이 없는 페이지는 "비어
    // 있음"으로 적고 예산을 쓰지 않는다. brick이 모자라면 더 낮은 순위(더 세밀한 단계, 같은 단계는
    // 더 먼 페이지)의 brick을 빼앗고, 그런 페이지가 없으면 그 후보를 남긴다(BrickOverflow가
    // 오른다). measure가 없으면 모든 페이지의 비용이 1이다. 오류: 할당 실패.
    Result<void> TakeUpdates(const VoxelUpdateBudget& budget, VoxelPageMeasure measure, void* user,
                             Array<VoxelPageUpdate>& out) noexcept;

    // 마지막 Update와 그 뒤 TakeUpdates에서 창이 옮겨졌거나 brick이 사라진 단계의 비트다(갱신한
    // 페이지의 단계는 넣지 않는다).
    uint32 ChangedLevels() const noexcept {
        return changedLevels_;
    }

    // 페이지와 겹친 행마다 visit(row)를 오름차순으로 부른다(마지막 Update 기준).
    template <typename Visit>
    void EachRow(const VoxelPageUpdate& page, Visit&& visit) const {
        const Page* entry = Find(page.layer, page.level, page.page);
        for (uint32 node = entry != nullptr ? entry->firstRow : NoRow; node != NoRow;
             node = rowNodes_[node].next) {
            visit(rowNodes_[node].row);
        }
    }

    // 마지막 Update의 windowPages가 이 페이지를 점유했는가다(동적 층은 늘 거짓).
    bool InWindowPages(const VoxelPageUpdate& page) const noexcept;
    // 마지막 Update의 인스턴스 묶음 점유(staticCounts·movableCounts)가 이 페이지에 닿는가다.
    bool InGroupPages(const VoxelPageUpdate& page) const noexcept;

    // 단계의 창 최소 페이지 좌표(world)다.
    IntVec3 WindowOrigin(uint32 level) const noexcept;
    // world 페이지의 brick(없으면 VoxelNoBrick)과 상태다(창 밖이면 없음). 만들었는데 brick이 없으면
    // 비어 있는 페이지다.
    uint32 BrickOf(VoxelLayer layer, uint32 level, const IntVec3& page) const noexcept;
    bool IsOccupied(VoxelLayer layer, uint32 level, const IntVec3& page) const noexcept;
    bool IsBuilt(VoxelLayer layer, uint32 level, const IntVec3& page) const noexcept;
    bool IsDirty(VoxelLayer layer, uint32 level, const IntVec3& page) const noexcept;
    uint32 FreeBrickCount() const noexcept;
    // 페이지 표 칸 수(단계 × P³)다.
    usize PageTableTexelCount() const noexcept;
    // 페이지 표를 채운다(36.5절 VC2b — 칸 = 단계 × P³ + (z × P + y) × P + x, x·y·z는 toroidal
    // 칸, 곧 R32Uint 3D 텍스처 P × P × (P × 단계)의 texel 순서). 값은 두 층의
    // VoxelPageTableEntry다: 비점유와 비어 있음은 VoxelNoBrick, 아직 만들지 않은 점유 페이지는
    // VoxelUnbuiltBrick. 오류: out 크기가 PageTableTexelCount가 아니면 false.
    bool FillPageTable(Span<uint32> out) const noexcept;
    // brick이 모자라 남긴 후보의 누적 수다.
    uint64 BrickOverflow() const noexcept {
        return brickOverflow_;
    }

    const VoxelConeTracingSettings& Settings() const noexcept {
        return settings_;
    }

private:
    static constexpr uint32 NoRow = 0xFFFF'FFFFu;

    struct Page {
        IntVec3 page;
        uint32 brick = VoxelNoBrick;
        uint32 firstRow = NoRow;
        bool live = false;
        bool occupied = false;
        // windowPages가 점유했다.
        bool windowPage = false;
        // staticCounts나 movableCounts가 점유했다.
        bool groupPage = false;
        // 내용을 아는가다(brick이 없으면 비어 있다).
        bool built = false;
        bool dirty = false;
        // 표면이 있다고 잰 적이 있는가다(brick이 없을 때 다시 재지 않는다).
        bool hasSurface = false;
        // dirty가 된 프레임과 마지막으로 뽑힌 프레임이다.
        uint64 dirtySince = 0;
        uint64 takenFrame = 0;
    };

    struct RowNode {
        uint32 row = 0;
        uint32 next = NoRow;
    };

    // 이번 프레임 갱신 후보다. rank는 만든 페이지의 점수다.
    struct Candidate {
        usize index = 0;
        uint32 level = 0;
        int32 distance = 0;
        bool built = false;
        double rank = 0.0;
    };

    struct TakeState;

    usize SlotOf(uint32 level, const IntVec3& page) const noexcept;
    bool InWindow(uint32 level, const IntVec3& page) const noexcept;
    const Page* Find(VoxelLayer layer, uint32 level, const IntVec3& page) const noexcept;
    uint32 LevelOf(usize index) const noexcept;
    int32 DistanceOf(usize index) const noexcept;
    // 페이지 표에 적는 값(brick, 비어 있음, 아직 만들지 않음)이다.
    static uint32 TableValue(const Page& page) noexcept;
    void MarkPage(Page& page) noexcept;
    void ReleaseBrick(Page& page, uint32 level) noexcept;
    // 이번에 얻었지만 아무 내용도 넣지 않은 brick을 돌려준다(단계가 바뀐 것으로 보지 않는다).
    void ReturnUnusedBrick(Page& page) noexcept;
    Result<void> CollectCandidates() noexcept;
    bool TakePage(const Candidate& candidate, TakeState& state) noexcept;
    bool AcquireBrick(const Candidate& candidate, Page& page, TakeState& state) noexcept;
    void FindVictim(TakeState& state) noexcept;

    VoxelConeTracingSettings settings_;
    // 층마다 단계 × P³ 칸이다(정적 층 먼저).
    Array<Page> pages_;
    Array<RowNode> rowNodes_;
    Array<Candidate> candidates_;
    Array<IntVec3> origins_;
    Array<uint32> freeBricks_;
    Vec3d camera_;
    bool configured_ = false;
    uint32 changedLevels_ = 0;
    uint64 brickOverflow_ = 0;
    uint64 frame_ = 0;
};

} // namespace rocks::render
