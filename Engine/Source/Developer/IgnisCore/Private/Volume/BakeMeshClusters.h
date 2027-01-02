#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <IgnisCore/Scene/BakeMesh.h>

#include "../Scene/BakeBox.h"

namespace rocks::ignis {

// 묶음 하나의 삼각형 수의 상한이다.
inline constexpr uint32 BakeClusterTriangles = 256;

// 한 section의 가까운 삼각형 묶음이다.
struct BakeMeshCluster {
    // 지역 상자다.
    BakeBox box;
    // BakeMeshClusters::triangles 안의 범위다.
    uint32 first = 0;
    uint32 count = 0;
};

// 메시의 삼각형을 공간에서 가까운 것끼리 나눈 묶음이다(Docs/Design/Ignis 14.18.4절 "계산 순서").
// 인스턴스가 많아도 메시마다 하나만 만든다.
//
// 사용 예:
//   BakeMeshClusters clusters(allocator);
//   if (clusters.Build(mesh) == ErrorCode::None && clusters.CountOf(0) != 0) {
//       const Span<const uint32> triangles = clusters.TrianglesOf(clusters.FirstOf(0));
//   }
class BakeMeshClusters {
public:
    explicit BakeMeshClusters(Allocator& allocator) noexcept
        : clusters_(allocator), triangles_(allocator), sections_(allocator) {
    }

    // mesh의 section마다 묶는다. 결과는 mesh만으로 정해진다. 결정적 부동소수점 상태에서 부른다.
    // 실패: OutOfMemory.
    ErrorCode Build(const BakeMesh& mesh) noexcept;

    // section의 첫 묶음 번호다.
    uint32 FirstOf(uint32 section) const noexcept {
        return sections_[section];
    }

    // section의 묶음 수다. 만들지 않은 메시는 부르지 않는다.
    uint32 CountOf(uint32 section) const noexcept {
        return sections_[section + 1] - sections_[section];
    }

    const BakeMeshCluster& At(uint32 cluster) const noexcept {
        return clusters_[cluster];
    }

    // cluster의 삼각형마다 첫 색인의 자리(BakeMesh::indices)다.
    Span<const uint32> TrianglesOf(uint32 cluster) const noexcept {
        const BakeMeshCluster& at = clusters_[cluster];
        return triangles_.View().Slice(at.first, at.count);
    }

private:
    Array<BakeMeshCluster> clusters_;
    Array<uint32> triangles_;
    // section마다 첫 묶음의 번호다. 원소가 하나 더 있다.
    Array<uint32> sections_;
};

} // namespace rocks::ignis
