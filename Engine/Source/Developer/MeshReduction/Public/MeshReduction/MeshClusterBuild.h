#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// 삼각형을 작은 cluster로 나누고 cluster를 이웃끼리 묶는다(Docs/Design/Polyte 2.3·2.4절).
namespace rocks {

// cluster 하나의 상한이다. 라이브러리가 받는 범위는 정점 3–256, 삼각형 1–512다.
struct MeshClusterLimits {
    uint32 maxVertices = 256;
    // 이 수보다 적으면 크기 때문에 나누지 않는다. maxTriangles 이하여야 한다. 떨어진 조각의 끝처럼
    // 어쩔 수 없는 곳은 이보다 적을 수 있다.
    uint32 minTriangles = 96;
    uint32 maxTriangles = 128;
};

struct MeshCluster {
    // MeshClusterList::indices 안 첫 삼각형과 삼각형 수다.
    uint32 firstTriangle = 0;
    uint32 triangleCount = 0;
    // cluster가 쓰는 서로 다른 정점 수다.
    uint32 vertexCount = 0;
};

// 나눈 결과다. cluster마다의 삼각형이 indices에 차례로 있고, 값은 입력 정점 번호다. 모든 입력
// 삼각형이 정확히 한 번 든다.
struct MeshClusterList {
    explicit MeshClusterList(Allocator& allocator) noexcept
        : clusters(allocator), indices(allocator) {
    }

    Array<MeshCluster> clusters;
    Array<uint32> indices;
};

// 삼각형을 이웃한 것끼리 cluster로 나눈다. cluster 안 삼각형은 정점을 다시 쓰는 순서다. 같은
// 입력이면 결과가 같다. out의 앞 내용은 버린다.
//
// 스레드: 여러 스레드가 서로 다른 out으로 함께 불러도 된다.
// 오류: 유한하지 않은 위치, 정점 수를 넘는 index, 범위 밖 상한이면 InvalidArgument, 할당 실패.
ROCKS_MESHREDUCTION_API Result<void> BuildMeshClusters(Span<const Vec3> positions,
                                                       Span<const uint32> indices,
                                                       const MeshClusterLimits& limits,
                                                       MeshClusterList& out) noexcept;

// cluster를 이웃끼리 targetSize개 안팎으로 묶는다. 한 묶음은 targetSize + targetSize / 3개를 넘지
// 않는다. 위치를 함께 쓰는 cluster가 먼저 묶이고, 남은 것은 가까운 것끼리 묶인다. 묶음 번호는
// 0부터이고 가까운 묶음이 가까운 번호를 가진다.
//
// 인자: clusters의 firstTriangle은 indices 안 자리다. groups는 cluster 수만큼이고 묶음 번호를
// 받는다. 반환: 묶음 수.
// 오류: 크기가 맞지 않거나 targetSize가 0이면 InvalidArgument, 할당 실패.
//
// 사용 예:
//   MeshClusterList list(allocator);
//   BuildMeshClusters(positions, indices, {}, list);
//   groups.TryResize(list.clusters.Size());
//   auto count = PartitionMeshClusters(positions, list.indices, list.clusters, 24, groups);
ROCKS_MESHREDUCTION_API Result<uint32> PartitionMeshClusters(Span<const Vec3> positions,
                                                             Span<const uint32> indices,
                                                             Span<const MeshCluster> clusters,
                                                             uint32 targetSize,
                                                             Span<uint32> groups) noexcept;

} // namespace rocks
