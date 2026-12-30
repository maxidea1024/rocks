#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PolyteBuild/PolyteDag.h>

#include "PolyteDroppedVoxels.h"
#include "PolyteGroupReduction.h"
#include "PolyteLevelGroups.h"
#include "PolytePlacement.h"
#include "PolyteVoxelSource.h"

// 계층 하나를 만든다(Docs/Design/Polyte 2.4절, 11.3.3절).
namespace rocks::polyte_build {

// 부품의 뿌리 전체를 한 덩어리로 본 것이다. 부품 공간이다.
struct PartRoots {
    explicit PartRoots(Allocator& allocator) noexcept : clusters(allocator) {
    }

    // 루트 묶음의 자식 cluster다.
    Array<uint32> clusters;
    PolyteSphere sphere;
    PolyteSphere lodSphere;
    float lodError = 0.0f;
    uint32 level = 0;
    // 부품 전체의 상자다.
    Vec3 boxMin{};
    Vec3 boxMax{};
};

// 붙임을 끼우며 계층을 만들 때 읽는 것이다. 붙임 자신은 PolyteDag::attachments에 있다.
struct AttachedParts {
    // 부품마다다(PolyteDag::parts와 같은 차례).
    Span<const PartRoots> roots;
    Span<const VoxelSurface* const> surfaces;
    // 붙임마다다.
    Span<const Placement> placements;
};

// 잎 cluster에서 구한 메시의 크기다.
struct LeafExtent {
    Vec3 boxMin{};
    Vec3 boxMax{};
    double surfaceArea = 0.0;
    uint32 triangleCount = 0;
    bool empty = true;
};

// dag의 끝에 계층 하나를 더한다. 여러 번 만들어 이어 놓을 수 있다: 부품을 먼저, 붙임이 든 메시를
// 나중에 만든다. settings의 정점과 index는 보지 않는다.
class DagBuilder {
public:
    // source는 채운 메시다. dag와 dropped는 여러 빌더가 이어서 쓴다. parts는 붙임이 없으면 비어
    // 있다.
    DagBuilder(const PolyteDagInput& settings, uint32 sectionCount, VoxelSurface& source,
               const AttachedParts& parts, DroppedVoxels& dropped, Allocator& scratch,
               PolyteDag& dag, PolyteDagIssue& issue) noexcept;

    // shrinkRoot가 참이면 하나 남은 voxel cluster를 더 작게 줄인다. 부품은 합친 뒤에 줄인다. 오류:
    // 할당 실패, 섹션이 지나치게 많음(Unsupported).
    Result<void> Run(bool shrinkRoot) noexcept;

    const LeafExtent& Leaves() const noexcept {
        return leaves_;
    }

    // Run 뒤의 루트 cluster다. 붙임이 없을 때만 부른다.
    Span<const uint32> Roots() const noexcept {
        return pending_.View();
    }

private:
    // 끼우기를 기다리는 붙임이다.
    struct Waiting {
        float lodError = 0.0f;
        uint32 attachment = 0;
    };

    // pending_의 항목은 cluster 번호이거나, 이 bit를 켠 붙임 번호다.
    static constexpr uint32 AttachmentBit = 1u << 31;

    static bool IsAttachment(uint32 item) noexcept {
        return (item & AttachmentBit) != 0;
    }

    const PartRoots& RootsOf(uint32 item) const noexcept {
        return parts_.roots[dag_.attachments[item & ~AttachmentBit].part];
    }

    const Placement& PlacementOf(uint32 item) const noexcept {
        return parts_.placements[item & ~AttachmentBit];
    }

    float ErrorOf(uint32 item) const noexcept;
    uint64 PendingClusters() const noexcept;

    Result<void> BuildLeaves() noexcept;
    Result<void> SortWaiting() noexcept;
    Result<bool> JoinAttachments(bool force) noexcept;
    Result<void> GroupPending(bool roots, LevelGroups& groups) const noexcept;
    Result<void> ReduceLevel() noexcept;
    Result<void> ReduceGroups(const LevelGroups& groups, Array<GroupReduction>& results) noexcept;
    Result<void> ReduceOne(const LevelGroups& groups, uint32 group,
                           GroupReduction& out) const noexcept;
    Result<void> ReduceItems(Span<const uint32> items, Span<const uint8> locked, uint32 brickLimit,
                             bool shrinkRoot, GroupReduction& out) const noexcept;
    Result<void> ReducePlaced(Span<const uint32> items, Span<const uint8> locked,
                              GroupReductionInput& reduction, GroupReduction& out) const noexcept;
    Result<void> ShrinkVoxelRoot() noexcept;
    Result<PolyteClusterGroup*> AddGroup(Span<const uint32> items) noexcept;
    Result<void> AddParents(Span<const uint32> items, const GroupReduction& result,
                            Array<uint32>& next) noexcept;
    Result<void> AddRoots() noexcept;

    const PolyteDagInput& settings_;
    uint32 sectionCount_ = 0;
    // 원본 메시와, 그 메시와 붙임에 쏘는 광선 구조다. voxel을 재는 묶음만 광선 구조를 쓴다.
    VoxelSurface& source_;
    AttachedParts parts_;
    // 묶음을 줄이며 뺀 칸이다. 다음 단계가 칸을 찾을 때 쓴다.
    DroppedVoxels& dropped_;
    Allocator& scratch_;
    PolyteDag& dag_;
    PolyteDagIssue& issue_;
    VoxelSource voxelSource_;
    LeafExtent leaves_;
    // 아직 묶이지 않은 것이다.
    Array<uint32> pending_;
    // 오차가 작은 것부터다. 앞의 nextWaiting_개는 끼웠다.
    Array<Waiting> waiting_;
    usize nextWaiting_ = 0;
    // 뿌리가 많아 거친 단계로 합치지 않는 붙임이다. pending_의 항목과 같은 값이다.
    Array<uint32> unmerged_;
};

} // namespace rocks::polyte_build
