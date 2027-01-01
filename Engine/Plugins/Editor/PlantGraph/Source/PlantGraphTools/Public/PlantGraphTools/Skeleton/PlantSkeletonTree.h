#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonFault.h>

// 뼈대의 부모와 자식 관계다(Docs/Design/Foliage 15.2절). 뼈대의 규칙을 함께 검사한다. 뼈대의 가지나
// branchPoints가 바뀌면 다시 만든다. 점의 자리와 굵기는 바꿔도 된다.
//
// 사용 예(뿌리부터 가지를 돈다):
//   PlantSkeletonFault fault;
//   PlantSkeletonTree tree(allocator);
//   if (auto built = tree.Build(skeleton, fault); !built) { ... }
//   for (const uint32 branch : tree.Order()) {
//       const uint32 parent = tree.Parent(branch);
//   }
//
// 스레드: 만든 뒤에는 여러 스레드가 함께 읽을 수 있다.
namespace rocks::plant {

class ROCKS_PLANTGRAPHTOOLS_API PlantSkeletonTree {
public:
    static constexpr uint32 NoBranch = NumericLimits<uint32>::Max();
    static constexpr usize MaxPoints = 1000000;
    static constexpr usize MaxBranches = 500000;

    explicit PlantSkeletonTree(Allocator& allocator) noexcept;

    // skeleton의 관계를 만든다. 오류: 규칙을 어기면 InvalidArgument와 fault, 할당 실패(fault는
    // None). 실패하면 빈 관계다.
    Result<void> Build(const PlantSkeleton& skeleton, PlantSkeletonFault& fault) noexcept;

    // 부모 가지의 색인이다. 줄기면 NoBranch다.
    uint32 Parent(uint32 branch) const noexcept {
        return links_[branch].parent;
    }

    // 첫 점이 부모의 몇째 점인지다. 줄기면 0이다.
    uint32 AttachIndex(uint32 branch) const noexcept {
        return links_[branch].attach;
    }

    // 바로 아래 가지의 색인이다. 붙은 점이 뿌리에 가까운 것부터이고, 같은 점이면 가지의 차례다.
    Span<const uint32> Children(uint32 branch) const noexcept {
        return children_.View().Slice(links_[branch].firstChild, links_[branch].childCount);
    }

    // 모든 가지의 색인이다. 부모가 늘 자식보다 먼저다. 가지 하나를 그 아래까지 마친 뒤 다음으로
    // 가고, 자식은 끝에 붙은 것부터다(UE RecursiveWalkBranchPoints의 차례 — 난수를 쓰는 노드가
    // 이 차례에 기댄다).
    Span<const uint32> Order() const noexcept {
        return order_.View();
    }

    // 배열들이 차지한 바이트다.
    usize ByteSize() const noexcept;

private:
    struct Link {
        uint32 parent = NoBranch;
        uint32 attach = 0;
        uint32 firstChild = 0;
        uint32 childCount = 0;
    };

    Result<PlantSkeletonFault> BuildLinks(const PlantSkeleton& skeleton) noexcept;
    Result<PlantSkeletonFault> CheckSharing(const PlantSkeleton& skeleton) noexcept;
    Result<void> SortChildren() noexcept;
    Result<PlantSkeletonFault> BuildOrder(const PlantSkeleton& skeleton) noexcept;
    void Clear() noexcept;

    Array<Link> links_;
    Array<uint32> children_;
    Array<uint32> order_;
};

} // namespace rocks::plant
