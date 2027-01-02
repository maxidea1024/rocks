#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <PlantGraphTools/Skeleton/PlantBudGrowth.h>

// 나무를 점과 가지로 나타낸 자료다(Docs/Design/Foliage 15.2절 — UE UPVData의 점과 가지 묶음).
// 식물 그래프의 노드 사이를 흐른다.
namespace rocks::plant {

// 점(눈) 하나다. 길이의 단위는 cm다.
struct PlantPoint {
    Vec3 position;
    float radius = 0.0f;
    // 뿌리와 씨앗에서 가지를 따라 잰 길이다.
    float lengthFromRoot = 0.0f;
    float lengthFromSeed = 0.0f;
    // 1 이상이고 뼈대 안에서 겹치지 않는다. 점을 빼도 남은 점의 번호는 그대로다.
    uint32 budNumber = 0;

    bool operator==(const PlantPoint& other) const noexcept = default;
};

// 가지 하나다. 점은 PlantSkeleton::branchPoints의 이어진 한 구간이다.
struct PlantBranch {
    // 1 이상이고 겹치지 않는다. 가지를 빼도 남은 가지의 번호는 그대로다.
    uint32 number = 0;
    // 부모 가지의 number다. 줄기면 0이다.
    uint32 parentNumber = 0;
    uint32 plantNumber = 0;
    // 줄기가 1이고 가지를 칠 때마다 1 는다.
    uint32 generation = 1;
    uint32 firstPoint = 0;
    uint32 pointCount = 0;
    // 줄기면 식물이 자란 해의 수다. 그 밖의 가지는 0이다.
    uint32 plantAge = 0;
    // 가지의 결정을 뽑는 계보의 키다. 자라서 생긴 가지가 아니면 0이다.
    uint64 key = 0;

    bool IsTrunk() const noexcept {
        return parentNumber == 0;
    }

    bool operator==(const PlantBranch& other) const noexcept = default;
};

// 뼈대 하나다. 식물이 여럿일 수 있다. 지켜야 할 규칙은 PlantSkeletonTree::Build가 검사한다.
//
// 사용 예(가지마다 끝의 높이):
//   for (const PlantBranch& branch : skeleton.branches) {
//       const Span<const uint32> points = skeleton.PointsOf(branch);
//       Use(skeleton.points[points[points.Size() - 1]].position.z);
//   }
//
// 스레드: 고치지 않는 동안 여러 스레드가 함께 읽을 수 있다.
struct PlantSkeleton {
    explicit PlantSkeleton(Allocator& allocator) noexcept
        : points(allocator), growth(allocator), branches(allocator), branchPoints(allocator) {
    }

    // 성장 자료가 있는지다. 점이 없으면 참이다.
    bool HasGrowth() const noexcept {
        return growth.Size() == points.Size();
    }

    // 뿌리 쪽부터 points의 색인이다. 줄기가 아니면 첫 점은 부모의 점이다. branchPoints를 고칠
    // 때까지 유효하다.
    Span<const uint32> PointsOf(const PlantBranch& branch) const noexcept {
        return branchPoints.View().Slice(branch.firstPoint, branch.pointCount);
    }

    // other의 내용을 이 뼈대에 복사한다. 오류: 할당 실패(내용이 섞일 수 있어 버려야 한다).
    ROCKS_PLANTGRAPHTOOLS_API Result<void> CopyFrom(const PlantSkeleton& other) noexcept;

    // 배열들이 차지한 바이트다.
    ROCKS_PLANTGRAPHTOOLS_API usize ByteSize() const noexcept;

    Array<PlantPoint> points;
    // 비었거나 points와 길이가 같다.
    Array<PlantBudGrowth> growth;
    Array<PlantBranch> branches;
    // 가지들의 점이다. 가지의 차례대로 빈틈없이 이어진다.
    Array<uint32> branchPoints;
    // 다음에 나는 눈과 가지의 번호다. 지금까지 쓴 모든 번호보다 크다. 빠진 것의 번호를 다시 쓰지
    // 않아야 번호로 기억한 편집이 다른 눈으로 옮겨 가지 않는다.
    uint32 nextBudNumber = 1;
    uint32 nextBranchNumber = 1;
};

} // namespace rocks::plant
